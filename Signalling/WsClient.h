#pragma once

#include <string>
#include <memory>
#include <functional>

#include <glib.h>

#include <openssl/types.h>

#include "RtspSession/Session.h"

#include "Config.h"


class WsClient final
{
public:
    struct SessionFactory;

    typedef std::function<void (WsClient&, unsigned statusCode)> Disconnected;

    enum class State
    {
        Disconnected,
        Connecting,
        Connected,
        Disconnecting,
    };

    struct Callbacks
    {
        virtual void onConnected() noexcept {};
        virtual void onDisconnected(unsigned statusCode) noexcept {};
    };

    struct AgentCredentials
    {
        std::string agentId;
        std::string accessToken;
    };

    WsClient(
        std::string&& trustedCAs,
        const WsClientConfig&,
        SessionFactory*,
        Callbacks*) noexcept;
    WsClient(
        const WsClientConfig& config,
        SessionFactory* sessionFactory,
        Callbacks* callbacks) noexcept :
        WsClient(std::string(), config, sessionFactory, callbacks) {}
    bool init(GMainLoop*, SSL_CTX* = nullptr) noexcept;
    ~WsClient() noexcept;

    State state() const noexcept;

    const std::string& clientId() const noexcept;
    const std::optional<WsClient::AgentCredentials>&
        agentCredentials() const noexcept;

    void connect() noexcept;
    // server may register new agent if no credentials provided
    void connectAsAgent(
        const std::string& clientId,
        const std::optional<AgentCredentials>& = {}) noexcept;
    void disconnect() noexcept;

private:
    struct Private;
    std::unique_ptr<Private> _p;
};

struct WsClient::SessionFactory
{
    virtual std::unique_ptr<rtsp::Session> createSession(
        const rtsp::Session::SendRequest& sendRequest,
        const rtsp::Session::SendResponse& sendResponse) noexcept { return nullptr; };

    virtual std::unique_ptr<rtsp::Session> createAgentSession(
        const std::string& clientId,
        const std::string& agentId,
        const std::string& accessToken,
        const rtsp::Session::SendRequest& sendRequest,
        const rtsp::Session::SendResponse& sendResponse) noexcept { return nullptr; };
};

inline bool operator == (
    const WsClient::AgentCredentials& x,
    const WsClient::AgentCredentials& y) noexcept
{
    return x.accessToken == y.accessToken && x.agentId == y.agentId;
}

inline bool operator != (
    const WsClient::AgentCredentials& x,
    const WsClient::AgentCredentials& y) noexcept
{
    return x.accessToken != y.accessToken || x.agentId != y.agentId;
}
