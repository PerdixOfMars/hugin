#pragma once
#include <nlohmann/json.hpp>
#include <telnetpp/client_option.hpp>
#include <telnetpp/server_option.hpp>

#include <functional>
#include <string_view>
namespace hugin {
//* =========================================================================
/// \brief Install on one Telnet session, then call activate().
//* =========================================================================
class remote_client final : public telnetpp::client_option
{
public:
    //* =========================================================================
    /// \brief Consume only completed presentations on this session.
    //* =========================================================================
    remote_client(
        telnetpp::session &session,
        std::function<void(std::string_view)> commit);
    //* =========================================================================
    /// \brief Request a fresh baseline after initial connection or refusal.
    //* =========================================================================
    void activate();
    //* =========================================================================
    /// \brief Supply decoded terminal bytes from session::async_read in order.
    //* =========================================================================
    void append(telnetpp::bytes data);
    //* =========================================================================
    /// \brief Request completion after ordinary keyboard or resize input.
    //* =========================================================================
    void sync(bool inspect);
    //* =========================================================================
    /// \brief Poll after each read. Throws on refusal or failed
    /// synchronisation.
    //* =========================================================================
    bool ready() const;
    //* =========================================================================
    /// \brief Return the last requested content for a read-only session.
    //* =========================================================================
    nlohmann::json const &snapshot() const;

private:
    void handle_subnegotiation(telnetpp::bytes bytes) override;
    void reject();
    std::function<void(std::string_view)> commit_;
    std::string partial_, error_;
    nlohmann::json content_;
    std::uint64_t revision_ = 0, id_ = 0;
    bool waiting_ = false, inspect_ = false;
};

//* =========================================================================
/// \brief One authorised connection. Serialize calls with the terminal writer.
//* =========================================================================
class remote_server final : public telnetpp::server_option
{
public:
    //* =========================================================================
    /// \brief Install on the same session as the terminal options.
    //* =========================================================================
    explicit remote_server(telnetpp::session &session);
    //* =========================================================================
    /// \brief Mark the end of one coherent presentation.
    //* =========================================================================
    void presented();
    //* =========================================================================
    /// \brief Whether the application owes a reply.
    //* =========================================================================
    bool pending() const;
    //* =========================================================================
    /// \brief Whether the reply requires a component tree.
    //* =========================================================================
    bool inspecting() const;
    //* =========================================================================
    /// \brief Acknowledge resolved input at the current revision.
    //* =========================================================================
    void complete(nlohmann::json content = nullptr);
    //* =========================================================================
    /// \brief Reject a request without acknowledging input.
    //* =========================================================================
    void fail(std::string_view code);

private:
    void handle_subnegotiation(telnetpp::bytes bytes) override;
    void mark();
    bool send(nlohmann::json message);
    std::uint64_t revision_ = 0, id_ = 0;
    bool waiting_ = false, inspect_ = false;
};

}  // namespace hugin
