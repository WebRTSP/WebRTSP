#pragma once

#include <optional>

#include <glib.h>

#include "RtspSession/Session.h"


class SoupWsClient final
{
public:
    struct SessionFactory;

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

    SoupWsClient(
        const std::string& url,
        SessionFactory*,
        Callbacks*) noexcept;
    ~SoupWsClient() noexcept;

    State state() const noexcept;

    const std::string& clientId() const noexcept;
    const std::optional<AgentCredentials>& agentCredentials() const noexcept;

    // server may register new agent if no credentials provided
    bool connect(
        const std::string& clientId,
        const AgentCredentials&) noexcept;
    void disconnect() noexcept;

private:
    struct Private;
    std::unique_ptr<Private> _p;
};

struct SoupWsClient::SessionFactory
{
    virtual std::unique_ptr<rtsp::Session> createAgentSession(
        const std::string& clientId,
        const std::string& agentId,
        const std::string& accessToken,
        const rtsp::Session::SendRequest& sendRequest,
        const rtsp::Session::SendResponse& sendResponse) noexcept { return nullptr; };
};

inline bool operator == (
    const SoupWsClient::AgentCredentials& x,
    const SoupWsClient::AgentCredentials& y) noexcept
{
    return x.accessToken == y.accessToken && x.agentId == y.agentId;
}

inline bool operator != (
    const SoupWsClient::AgentCredentials& x,
    const SoupWsClient::AgentCredentials& y) noexcept
{
    return x.accessToken != y.accessToken || x.agentId != y.agentId;
}
