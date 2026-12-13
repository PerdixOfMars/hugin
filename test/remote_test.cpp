#include <gtest/gtest.h>
#include <hugin/remote.hpp>
#include <hugin/session.hpp>
#include <telnetpp/options/echo/client.hpp>
#include <telnetpp/session.hpp>
namespace {
struct channel
{
    std::string &out;
    std::string_view input;
    void write(telnetpp::bytes bytes)
    {
        out.append(bytes.begin(), bytes.end());
    }
    bool is_alive() const
    {
        return true;
    }
    void close()
    {
    }
    void async_read(std::function<void(telnetpp::bytes)> const &read)
    {
        read(
            {reinterpret_cast<telnetpp::byte const *>(input.data()),
             input.size()});
    }
};
struct endpoint
{
    channel transport;
    telnetpp::session session{transport};
    explicit endpoint(std::string &out) : transport{out, {}}
    {
    }
    void feed(std::string_view data, auto pass)
    {
        transport.input = data;
        session.async_read([&](telnetpp::bytes bytes) {
            if (!bytes.empty()) pass(bytes);
        });
    }
};
struct receiver : endpoint
{
    std::string &screen;
    hugin::remote_client option;
    receiver(std::string &out, std::string &display)
      : endpoint(out),
        screen(display),
        option(session, [this](auto bytes) { screen += bytes; })
    {
        session.install(option);
        option.activate();
    }
    void receive(std::string_view bytes)
    {
        feed(bytes, [&](auto data) { option.append(data); });
        (void)option.ready();
    }
};
struct publisher : endpoint
{
    hugin::remote_server option{session};
    explicit publisher(std::string &out) : endpoint(out)
    {
        session.install(option);
    }
    void receive(std::string_view bytes, auto pass)
    {
        feed(bytes, [&](auto data) {
            pass(
                std::string_view(
                    reinterpret_cast<char const *>(data.data()), data.size()));
        });
    }
};
}  // namespace
TEST(Remote, OrderedObservations)
{
    std::string upstream, downstream, screen, input;
    receiver reader(upstream, screen);
    auto &client = reader.option;
    publisher writer(downstream);
    auto &server = writer.option;
    auto deliver = [&] {
        writer.receive(
            std::exchange(upstream, {}), [&](auto s) { input += s; });
    };

    deliver();
    server.presented();
    reader.receive(std::exchange(downstream, {}) + "Extracted");
    EXPECT_TRUE(client.ready());
    EXPECT_TRUE(screen.empty());
    upstream += "\x1b";
    client.sync(true);
    deliver();
    EXPECT_EQ("\x1b", input);
    ASSERT_TRUE(server.pending());
    EXPECT_TRUE(server.inspecting());
    server.presented();
    for (char c : std::exchange(downstream, {})) reader.receive({&c, 1});
    EXPECT_EQ("Extracted", screen);
    EXPECT_FALSE(client.ready());
    downstream += "Hub";
    server.presented();
    server.complete({
        {"type",     "button"               },
        {"name",     "Back"                 },
        {"position", {{"x", 1}, {"y", 2}}   },
        {"children", nlohmann::json::array()}
    });
    reader.receive(std::exchange(downstream, {}) + "partial");
    EXPECT_EQ("ExtractedHub", screen);
    ASSERT_TRUE(client.ready());
    auto view = hugin::session::from_snapshot(client.snapshot());
    EXPECT_EQ("Back", view.find(hugin::by::role_name("button", "Back")).name());
    auto frozen = hugin::session::from_snapshot(client.snapshot())
                      .find(hugin::by::role_name("button", "Back"));
    EXPECT_THROW(frozen.click(), std::logic_error);
    EXPECT_THROW(view.send_text("abc"), std::logic_error);
    client.sync(false);
    deliver();
    server.complete();
    reader.receive(downstream);
    EXPECT_TRUE(client.ready());
    EXPECT_THROW(client.snapshot(), std::logic_error);
}
TEST(Remote, NegotiationAndErrors)
{
    std::string wire, plain;

    auto pass = [&](auto s) { plain += s; };
    publisher writer(wire);
    auto &server = writer.option;
    server.presented();
    EXPECT_TRUE(wire.empty());

    receiver reader(wire, plain);
    auto &client = reader.option;
    auto offer = std::exchange(wire, {});
    writer.receive(offer, pass);
    reader.receive(std::exchange(wire, {}));
    ASSERT_TRUE(client.ready());
    client.sync(false);
    EXPECT_THROW(client.sync(false), std::logic_error);
    writer.receive(std::exchange(wire, {}), pass);
    server.fail("incomplete-input");
    EXPECT_THROW(reader.receive(std::exchange(wire, {})), std::runtime_error);
    writer.receive("\xff\xfa\xc6{}\xff\xf0", pass);
    EXPECT_EQ("\xff\xfc\xc6", wire);
    wire.clear();
    writer.receive("\xff\xfa\xc6{}\xff\xf0", pass);
    EXPECT_TRUE(wire.empty());
    EXPECT_TRUE(plain.empty());
    writer.receive(offer, pass);
    EXPECT_FALSE(wire.empty());
    wire.clear();
    writer.receive(
        "\xff\xfa\xc6" + std::string(1048577, 'x') + "\xff\xf0", pass);
    EXPECT_EQ("\xff\xfc\xc6", wire);
    receiver denied(wire, plain);
    EXPECT_THROW(denied.receive("\xff\xfc\xc6"), std::runtime_error);
}

TEST(Remote, RejectedSessionsCannotLeakUnfinishedOutput)
{
    std::string wire, screen;
    receiver reader(wire, screen);
    auto &client = reader.option;
    auto baseline =
        "\xff\xfb\xc6\xff\xfa\xc6"
        R"({"v":1,"type":"presented","revision":1})"
        "\xff\xf0";
    reader.receive(baseline);
    client.sync(false);
    EXPECT_THROW(
        reader.receive(
            "partial\xff\xfa\xc6"
            R"({"v":1,"type":"synced","revision":1,"id":2})"
            "\xff\xf0"),
        std::runtime_error);
    EXPECT_THROW(client.ready(), std::runtime_error);
    reader.feed("\xff\xfc\xc6", [](auto) {});
    client.activate();
    reader.receive(baseline);
    EXPECT_TRUE(screen.empty());
}
TEST(Remote, RejectsInvalidRequestsAndLimitsInspection)
{
    std::string wire, plain;
    publisher writer(wire);
    auto &server = writer.option;
    auto read = [&](std::string const &bytes) {
        for (char c : bytes)
            writer.receive({&c, 1}, [&](auto span) { plain += span; });
    };
    auto start = [&] {
        if (!server.active() && !wire.empty()) read("\xff\xfe\xc6");
        read("\xff\xfd\xc6");
        wire.clear();
    };
    server.presented();
    auto request = R"({"type":"sync","id":1,"v":1,"inspect":true})";
    auto packet = [](std::string payload) {
        return "\xff\xfa\xc6" + payload + "\xff\xf0";
    };
    for (auto invalid :
         {std::string(R"({"v":1,"v":1,"type":"sync","id":1,"inspect":false})"),
          std::string(request) + std::string(1, '\0'),
          std::string(R"({"v":1,"type":"sync","id":0,"inspect":true})"),
          std::string(R"({"v":2,"type":"sync","id":1,"inspect":true})")})
    {
        start();
        read(packet(invalid));
        EXPECT_EQ("\xff\xfc\xc6", wire);
        EXPECT_FALSE(server.pending());
    }
    start();
    read(packet(request));
    server.complete();
    EXPECT_NE(std::string::npos, wire.find("inspection-unavailable"));
    read(packet(request));
    EXPECT_FALSE(server.pending());
    start();
    read(packet(request));
    server.complete({
        {"text", std::string(1048576, 'x')}
    });
    EXPECT_NE(std::string::npos, wire.find("snapshot-too-large"));
    std::string other = "a\xff\xff\xff\xfb\x01\xff\xfa\x1f\xff\xff\xff\xf0";
    read(other);
    EXPECT_EQ(plain, "a\xff");
}
TEST(Remote, SharesSessionWithEcho)
{
    std::string wire, screen;
    receiver reader(wire, screen);
    telnetpp::options::echo::client echo(reader.session);
    reader.session.install(echo);
    reader.receive(
        "\xff\xfb\x01\xff\xfb\xc6"
        "abc\xff\xff"
        "\xff\xfa\xc6"
        R"({"type":"presented","revision":1,"v":1})"
        "\xff\xf0");
    EXPECT_TRUE(echo.active());
    EXPECT_TRUE(reader.option.ready());
    EXPECT_EQ("abc\xff", screen);
}

TEST(Remote, DisablingCancelsPendingInspectionAndRequiresNewBaseline)
{
    std::string wire, screen;
    receiver reader(wire, screen);
    publisher writer(wire);
    auto to_server = [&] {
        writer.receive(std::exchange(wire, {}), [](auto) {});
    };
    auto to_client = [&] { reader.receive(std::exchange(wire, {})); };
    to_server();
    to_client();
    EXPECT_FALSE(reader.option.ready());
    EXPECT_THROW(reader.option.sync(false), std::logic_error);
    writer.option.presented();
    to_client();
    reader.option.sync(true);
    to_server();
    ASSERT_TRUE(writer.option.pending());
    reader.option.deactivate();
    to_server();
    EXPECT_FALSE(writer.option.pending());
    EXPECT_THROW(to_client(), std::runtime_error);
    writer.option.presented();
    EXPECT_TRUE(wire.empty());
    reader.option.activate();
    EXPECT_FALSE(reader.option.ready());
    EXPECT_THROW(reader.option.snapshot(), std::logic_error);
    to_server();
    to_client();
    ASSERT_TRUE(reader.option.ready());
    reader.option.sync(false);
    to_server();
    EXPECT_TRUE(writer.option.pending());
    writer.option.complete();
    to_client();
    EXPECT_TRUE(reader.option.ready());
}
TEST(Remote, DecodedPayloadLimitAppliesAfterTelnetAssembly)
{
    std::string wire;
    publisher writer(wire);
    writer.option.presented();
    auto feed = [&](std::string const &packet) {
        writer.receive(packet, [](auto) {});
    };
    feed("\xff\xfd\xc6");
    wire.clear();
    std::string payload =
        R"({"type":"sync","id":9007199254740991,"v":1,"inspect":false})";
    payload.resize(1048576, ' ');
    feed("\xff\xfa\xc6" + payload);
    EXPECT_FALSE(writer.option.pending());
    feed("\xff\xf0");
    ASSERT_TRUE(writer.option.pending());
    writer.option.complete();
    EXPECT_NE(std::string::npos, wire.find("9007199254740991"));
    wire.clear();
    feed(
        "\xff\xfa\xc6"
        R"({"type":"sync","id":9007199254740992,"v":1,"inspect":false})"
        "\xff\xf0");
    EXPECT_EQ("\xff\xfc\xc6", wire);
}
