#include "SoupWsClient.h"

#include <cassert>

#include "CxxPtr/GlibPtr.h"
#include "CxxPtr/GioPtr.h"
#include "CxxPtr/SoupPtr.h"

#include "RtspParser/RtspParser.h"
#include "RtspParser/RtspSerialize.h"

#include "Log.h"


#define SESSION "[{}]" " "

namespace
{
    const auto Log = SoupWsClientLog;
}

struct SoupWsClient::Private final
{
    Private(
        SoupWsClient*,
        const std::string& url,
        SessionFactory*,
        SoupWsClient::Callbacks*) noexcept;
    ~Private() noexcept;

    void onConnectResult(SoupSession*, GAsyncResult*) noexcept;

    void onMessage(SoupWebsocketConnection*, SoupWebsocketDataType, GBytes*) noexcept;
    void onError(SoupWebsocketConnection*, GError*) noexcept;
    void onClosed(SoupWebsocketConnection*) noexcept;

    bool onMessage(const char* message, unsigned messageSize) noexcept;
    void sendRequest(const rtsp::Request*) noexcept;
    void sendResponse(const rtsp::Response*) noexcept;

    void reset() noexcept;

    const char * dummy = "dummy";

    SoupWsClient *const owner;

    const std::string url;

    SessionFactory *const sessionFactory;
    SoupWsClient::Callbacks *const callbacks;

    std::string clientId;
    std::optional<AgentCredentials> agentCredentials;

    SoupSessionPtr soupSession;
    SoupMessagePtr soupConnectMessage;
    GCancellablePtr connectionCancel;

    SoupWebsocketConnectionPtr soupConnection;
    gulong messageHandlerId = 0;
    gulong errorHandlerId = 0;
    gulong closedHandlerId = 0;

    std::unique_ptr<rtsp::Session> rtspSession;
};

SoupWsClient::Private::Private(
    SoupWsClient* owner,
    const std::string& url,
    SessionFactory* sessionFactory,
    SoupWsClient::Callbacks* callbacks) noexcept :
    owner(owner),
    url(url),
    sessionFactory(sessionFactory),
    callbacks(callbacks)
{
}

SoupWsClient::Private::~Private() noexcept
{
    assert(!soupSession && !soupConnectMessage && !connectionCancel && !soupConnection);
}

void SoupWsClient::Private::onConnectResult(
    SoupSession* session,
    GAsyncResult* result) noexcept
{
    assert(soupConnectMessage && soupSession && connectionCancel && !soupConnection);
    assert(!clientId.empty() == agentCredentials.has_value());
    assert(soupSession.get() == session);
    assert(!rtspSession);

    SoupMessagePtr connectMessage = std::move(soupConnectMessage);
    connectionCancel.reset();

    GError* error = nullptr;
    soupConnection.reset(
        soup_session_websocket_connect_finish(session, result, &error));
    GErrorPtr errorPtr(error);

    if(!soupConnection) {
        Log()->error("Failed to connect to server: {}", error->message);

        reset();

        if(callbacks) {
            const SoupStatus status = soup_message_get_status(connectMessage.get());
            callbacks->onDisconnected(status);
        }

        return;
    }

    assert(!messageHandlerId && !errorHandlerId && !closedHandlerId);
    messageHandlerId = g_signal_connect(
        soupConnection.get(),
        "message",
        G_CALLBACK(+ [] (SoupWebsocketConnection* connection,
            SoupWebsocketDataType type,
            GBytes* message,
            gpointer userData)
        {
            static_cast<SoupWsClient::Private*>(userData)->onMessage(
                connection,
                type,
                message);
        }),
        this);
    errorHandlerId = g_signal_connect(
        soupConnection.get(),
        "error",
        G_CALLBACK(+ [] (
            SoupWebsocketConnection* connection,
            GError* error,
            gpointer userData)
        {
            static_cast<SoupWsClient::Private*>(userData)->onError(
                connection,
                error);
        }),
        this);
    closedHandlerId = g_signal_connect(
        soupConnection.get(),
        "closed",
        G_CALLBACK(+ [] (SoupWebsocketConnection* connection, gpointer userData) {
            static_cast<SoupWsClient::Private*>(userData)->onClosed(connection);
        }),
        this);

    if(!clientId.empty() != agentCredentials.has_value()) {
        owner->disconnect();
        return;
    }

    if(clientId.empty() && !agentCredentials.has_value()) {
        assert(false); // FIXME! not implemented yet
    } else {
        Log()->info(
            "Connected to server as agent. Client Id: {}, Agent Id: {}",
            clientId,
            agentCredentials->agentId);

        SoupMessageHeaders* headers =
            soup_message_get_request_headers(connectMessage.get());
        const char* replyClientId = soup_message_headers_get_one(headers, "webrtsp-client-id");
        const char* replyAgentId = soup_message_headers_get_one(headers, "webrtsp-agent-id");
        const char* replyAccessToken = soup_message_headers_get_one(headers, "webrtsp-token");

        assert(clientId == replyClientId && agentCredentials->agentId == replyAgentId);
        if(clientId != replyClientId || agentCredentials->agentId != replyAgentId) {
            owner->disconnect();
            return;
        }

        rtspSession = sessionFactory->createAgentSession(
            clientId,
            agentCredentials->agentId,
            replyAccessToken ? replyAccessToken : agentCredentials->accessToken,
            [this] (const rtsp::Request* request) { sendRequest(request); },
            [this] (const rtsp::Response* response) { sendResponse(response); });
    }

    if(!rtspSession) {
        Log()->error("Failed to create session. Requesting connection close...");
        owner->disconnect();
        return;
    }

    if(!rtspSession->onConnected()) {
        Log()->error(
            SESSION "Session requested connection close in onConnected handler",
            rtspSession->sessionLogId);
        owner->disconnect();
        return;
    }

    if(callbacks)
        callbacks->onConnected();
}

void SoupWsClient::Private::onMessage(
    SoupWebsocketConnection* connection,
    SoupWebsocketDataType dataType,
    GBytes* message) noexcept
{
    assert(soupConnection.get() == connection);

    if(dataType != SOUP_WEBSOCKET_DATA_TEXT) {
        owner->disconnect();
        return;
    }

    gsize messageSize;
    const char* rtspMessage =
        static_cast<const char*>(g_bytes_get_data(message, &messageSize));
    if(!rtspMessage || !messageSize) {
        owner->disconnect();
        return;
    }

    if(!onMessage(rtspMessage, messageSize)) {
        owner->disconnect();
        return;
    }
}

void SoupWsClient::Private::onError(
    SoupWebsocketConnection* connection,
    GError* /*error*/) noexcept
{
    assert(soupConnection.get() == connection);

    reset(); // FIXME? is close required?

    if(callbacks)
        callbacks->onDisconnected(rtsp::StatusCode::NONE);
}

void SoupWsClient::Private::onClosed(
    SoupWebsocketConnection* connection) noexcept
{
    assert(soupConnection.get() == connection);

    reset();

    if(callbacks)
        callbacks->onDisconnected(rtsp::StatusCode::NONE);
}

void SoupWsClient::Private::reset() noexcept
{
    rtspSession.reset();

    clientId.clear();
    agentCredentials.reset();

    if(soupConnection) {
        assert(messageHandlerId && errorHandlerId && closedHandlerId);
        g_signal_handler_disconnect(soupConnection.get(), messageHandlerId);
        g_signal_handler_disconnect(soupConnection.get(), errorHandlerId);
        g_signal_handler_disconnect(soupConnection.get(), closedHandlerId);
    }
    messageHandlerId = 0;
    errorHandlerId = 0;
    closedHandlerId = 0;

    soupConnection.reset();
    soupConnectMessage.reset();
    connectionCancel.reset();
    soupSession.reset();
}

void SoupWsClient::Private::sendRequest(const rtsp::Request* request) noexcept
{
    if(!request) {
        owner->disconnect();
        return;
    }

    if(owner->state() != State::Connected) {
        Log()->error("sendRequest called in invalid internal state");
        return;
    }

    const std::string serializedRequest = rtsp::Serialize(*request);
    if(serializedRequest.empty()) {
        owner->disconnect();
        return;
    }

    if(Log()->level() <= spdlog::level::trace) {
        std::string logMessage;
        logMessage.reserve(serializedRequest.size());
        std::remove_copy(
            serializedRequest.begin(),
            serializedRequest.end(),
            std::back_inserter(logMessage), '\r');
        Log()->trace(
            SESSION "SoupWsClient -> : {}",
            rtspSession->sessionLogId,
            logMessage);
    }

    soup_websocket_connection_send_text(
        soupConnection.get(),
        serializedRequest.c_str());
}

void SoupWsClient::Private::sendResponse(const rtsp::Response* response) noexcept
{
    if(!response) {
        owner->disconnect();
        return;
    }

    if(owner->state() != State::Connected) {
        Log()->error("sendResponse called in invalid internal state");
        return;
    }

    const std::string serializedResponse = rtsp::Serialize(*response);
    if(serializedResponse.empty()) {
        owner->disconnect();
        return;
    }

    if(Log()->level() <= spdlog::level::trace) {
        std::string logMessage;
        logMessage.reserve(serializedResponse.size());
        std::remove_copy(
            serializedResponse.begin(),
            serializedResponse.end(),
            std::back_inserter(logMessage), '\r');
        Log()->trace(
            SESSION "SoupWsClient -> : {}",
            rtspSession->sessionLogId,
            logMessage);
    }

    soup_websocket_connection_send_text(
        soupConnection.get(),
        serializedResponse.c_str());
}

bool SoupWsClient::Private::onMessage(
    const char* message,
    unsigned messageSize) noexcept
{
    assert(rtspSession);
    if(!rtspSession)
        return false;

    if(rtsp::IsRequest(message, messageSize)) {
        std::unique_ptr<rtsp::Request> requestPtr = std::make_unique<rtsp::Request>();
        if(!rtsp::ParseRequest(message, messageSize, requestPtr.get())) {
            Log()->error(
                SESSION "Failed to parse request:\n{}\nForcing session disconnect...",
                rtspSession->sessionLogId,
                std::string_view(message, messageSize));
            return false;
        }

        if(!rtspSession->handleRequest(std::move(requestPtr))) {
            rtspSession->log()->debug(
                SESSION "Failed to handle request:\n{}\nForcing session disconnect...",
                rtspSession->sessionLogId,
                std::string_view(message, messageSize));
            return false;
        }
    } else {
        std::unique_ptr<rtsp::Response > responsePtr =
            std::make_unique<rtsp::Response>();
        if(!rtsp::ParseResponse(message, messageSize, responsePtr.get())) {
            Log()->error(
                SESSION "Failed to parse response:\n{}\nForcing session disconnect...",
                rtspSession->sessionLogId,
                std::string_view(message, messageSize));
            return false;
        }

        if(!rtspSession->handleResponse(std::move(responsePtr))) {
            rtspSession->log()->error(
                SESSION "Failed to handle response:\n{}\nForcing session disconnect...",
                rtspSession->sessionLogId,
                std::string_view(message, messageSize));
            return false;
        }
    }

    return true;
}

SoupWsClient::SoupWsClient(
    const std::string& url,
    SessionFactory* sessionFactory,
    Callbacks* callbacks) noexcept :
    _p(std::make_unique<Private>(
        this,
        url,
        sessionFactory,
        callbacks))
{
}

SoupWsClient::~SoupWsClient() noexcept
{
    assert(state() == State::Disconnected); // FIXME! disconnect
}

SoupWsClient::State SoupWsClient::state() const noexcept
{
    if(!_p->soupSession) {
        assert(!_p->soupConnectMessage && !_p->connectionCancel && !_p->soupConnection);
        return State::Disconnected;
    }

    if(!_p->soupConnection) {
        assert(_p->soupConnectMessage && _p->connectionCancel);
        return g_cancellable_is_cancelled(_p->connectionCancel.get()) ?
            State::Disconnecting :
            State::Connecting;
    }

    switch(soup_websocket_connection_get_state(_p->soupConnection.get())) {
        case SOUP_WEBSOCKET_STATE_OPEN:
            return State::Connected;
        case SOUP_WEBSOCKET_STATE_CLOSING:
            return State::Disconnecting;
        case SOUP_WEBSOCKET_STATE_CLOSED:
            // return Disconnecting because "closed" hasn't arrived yet
            // (handler clears _p->soupConnection)
            assert(false); // just to debug this edge case
            return State::Disconnecting;
        default:
            assert(false);
            return State::Connected;
    }
}

const std::string& SoupWsClient::clientId() const noexcept
{
    return _p->clientId;
}

const std::optional<SoupWsClient::AgentCredentials>&
SoupWsClient::agentCredentials() const noexcept
{
    return _p->agentCredentials;
}

bool SoupWsClient::connect(
    const std::string& clientId,
    const AgentCredentials& agentCredentials) noexcept
{
    assert(!_p->soupConnectMessage && !_p->soupSession && !_p->soupConnection);
    if(_p->soupSession)
        return false;

    assert(state() == State::Disconnected);

    _p->clientId = clientId;
    _p->agentCredentials = agentCredentials;

    _p->soupConnectMessage.reset(soup_message_new(SOUP_METHOD_GET, _p->url.c_str()));
    if(!_p->soupConnectMessage)
        return false;

    _p->soupSession.reset(soup_session_new());

    SoupMessageHeaders* headers =
        soup_message_get_request_headers(_p->soupConnectMessage.get());

    soup_message_headers_append(headers, "webrtsp-client-id", clientId.c_str());
    soup_message_headers_append(headers, "webrtsp-agent-id", agentCredentials.agentId.c_str());
    soup_message_headers_append(headers, "webrtsp-token", agentCredentials.accessToken.c_str());

    _p->connectionCancel.reset(g_cancellable_new());

    char webrtspProtocol[] = "webrtsp";
    char* protocols[] = { webrtspProtocol, nullptr };
    soup_session_websocket_connect_async(
        _p->soupSession.get(),
        _p->soupConnectMessage.get(),
        nullptr, // origin
        protocols,
        G_PRIORITY_DEFAULT,
        _p->connectionCancel.get(),
        + [] (GObject* source, GAsyncResult* result, gpointer userData) {
            Private* p = static_cast<Private*>(userData);
            p->onConnectResult(SOUP_SESSION(source), result);
        },
        _p.get());

    assert(state() == State::Connecting);

    return true;
}

void SoupWsClient::disconnect() noexcept
{
    if(!_p->soupSession) {
        assert(!_p->soupConnectMessage && !_p->connectionCancel && !_p->soupConnection);
        assert(state() == State::Disconnected);
        return;
    }

    if(_p->connectionCancel) {
        assert(_p->soupConnectMessage && !_p->soupConnection);
        g_cancellable_cancel(_p->connectionCancel.get());
        assert(state() == State::Disconnecting);
        return;
    }

    assert(!_p->soupConnectMessage && !_p->connectionCancel && _p->soupConnection);
    SoupWebsocketConnection* connection = _p->soupConnection.get();
    switch(soup_websocket_connection_get_state(connection)) {
        case SOUP_WEBSOCKET_STATE_OPEN:
            soup_websocket_connection_close(
                connection,
                SOUP_WEBSOCKET_CLOSE_NORMAL,
                nullptr);
            break;
        case SOUP_WEBSOCKET_STATE_CLOSING:
            break;
        case SOUP_WEBSOCKET_STATE_CLOSED:
            break;
    }

    assert(state() == State::Disconnecting);
}
