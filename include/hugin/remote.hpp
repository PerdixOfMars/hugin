#pragma once
#include <nlohmann/json.hpp>

#include <functional>
#include <memory>
#include <string_view>
namespace hugin {
using wire_sink = std::function<void(std::string_view)>;
//* =========================================================================
/// \brief One option 198 client. Feed all incoming bytes starting at connection
/// open.
//* =========================================================================
class remote_client
{
public:
    //* =========================================================================
    /// \brief Bind the wire writer and the consumer of committed Telnet output.
    //* =========================================================================
    remote_client(wire_sink write, wire_sink commit);
    //* =========================================================================
    /// \brief Request automation.
    //* =========================================================================
    void start();
    //* =========================================================================
    /// \brief Decode an arbitrary fragment of the wire stream.
    //* =========================================================================
    void receive(std::string_view data);
    //* =========================================================================
    /// \brief Request completion after ordinary keyboard or resize input.
    //* =========================================================================
    void sync(bool inspect);
    //* =========================================================================
    /// \brief Whether the baseline or requested acknowledgement arrived.
    //* =========================================================================
    bool ready() const;
    //* =========================================================================
    /// \brief Return the last requested content for a read-only session.
    //* =========================================================================
    nlohmann::json const &snapshot() const;
    ~remote_client();

private:
    class impl;
    std::unique_ptr<impl> p_;
};

//* =========================================================================
/// \brief One authorised connection. Serialize calls with the terminal writer.
//* =========================================================================
class remote_server
{
public:
    //* =========================================================================
    /// \brief Bind a writer for raw Telnet bytes.
    //* =========================================================================
    explicit remote_server(wire_sink write);
    //* =========================================================================
    /// \brief Forward ordinary Telnet traffic in order while handling
    /// automation.
    //* =========================================================================
    void receive(std::string_view data, wire_sink const &forward);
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
    ~remote_server();

private:
    class impl;
    std::unique_ptr<impl> p_;
};

}  // namespace hugin
