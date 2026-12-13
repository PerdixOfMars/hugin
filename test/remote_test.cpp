#include <gtest/gtest.h>
#include <hugin/remote.hpp>
#include <hugin/session.hpp>

TEST(Remote, OrderedObservations)
{
    std::string upstream, downstream, screen, input;
    hugin::remote_client client(
        [&](auto s) { upstream += s; }, [&](auto s) { screen += s; });
    hugin::remote_server server([&](auto s) { downstream += s; });
    auto deliver = [&] {
        server.receive(
            std::exchange(upstream, {}), [&](auto s) { input += s; });
    };
    client.start();
    deliver();
    server.presented();
    client.receive(std::exchange(downstream, {}) + "Extracted");
    EXPECT_TRUE(client.ready());
    EXPECT_TRUE(screen.empty());
    upstream += "\x1b";
    client.sync(true);
    deliver();
    EXPECT_EQ("\x1b", input);
    ASSERT_TRUE(server.pending());
    EXPECT_TRUE(server.inspecting());
    server.presented();
    for (char c : std::exchange(downstream, {})) client.receive({&c, 1});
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
    client.receive(std::exchange(downstream, {}) + "partial");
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
    client.receive(downstream);
    EXPECT_TRUE(client.ready());
    EXPECT_THROW(client.snapshot(), std::logic_error);
}
TEST(Remote, NegotiationAndErrors)
{
    std::string wire, plain;
    auto send = [&](auto s) { wire += s; };
    auto pass = [&](auto s) { plain += s; };
    hugin::remote_client client(send, pass);
    hugin::remote_server server(send);
    server.presented();
    EXPECT_TRUE(wire.empty());
    client.start();
    auto offer = std::exchange(wire, {});
    server.receive(offer, pass);
    client.receive(std::exchange(wire, {}));
    ASSERT_TRUE(client.ready());
    client.sync(false);
    EXPECT_THROW(client.sync(false), std::logic_error);
    server.receive(std::exchange(wire, {}), pass);
    server.fail("incomplete-input");
    EXPECT_THROW(client.receive(std::exchange(wire, {})), std::runtime_error);
    server.receive("\xff\xfa\xc6{}\xff\xf0", pass);
    EXPECT_EQ("\xff\xfc\xc6", wire);
    wire.clear();
    server.receive("\xff\xfa\xc6{}\xff\xf0", pass);
    EXPECT_TRUE(wire.empty());
    EXPECT_TRUE(plain.empty());
    server.receive(offer, pass);
    EXPECT_FALSE(wire.empty());
    wire.clear();
    server.receive(
        "\xff\xfa\xc6" + std::string(1048577, 'x') + "\xff\xf0", pass);
    EXPECT_EQ("\xff\xfc\xc6", wire);
    hugin::remote_client denied(send, pass);
    denied.start();
    EXPECT_THROW(denied.receive("\xff\xfc\xc6"), std::runtime_error);
}

TEST(Remote, RejectedSessionsCannotLeakUnfinishedOutput)
{
    std::string wire, screen;
    hugin::remote_client client(
        [&](auto bytes) { wire += bytes; },
        [&](auto bytes) { screen += bytes; });
    client.start();
    auto baseline =
        "\xff\xfb\xc6\xff\xfa\xc6"
        R"({"v":1,"type":"presented","revision":1})"
        "\xff\xf0";
    client.receive(baseline);
    client.sync(false);
    EXPECT_THROW(
        client.receive(
            "partial\xff\xfa\xc6"
            R"({"v":1,"type":"synced","revision":1,"id":2})"
            "\xff\xf0"),
        std::runtime_error);
    EXPECT_FALSE(client.ready());
    client.start();
    client.receive(baseline);
    EXPECT_TRUE(screen.empty());
}
TEST(Remote, RejectsInvalidRequestsAndLimitsInspection)
{
    std::string wire, plain;
    hugin::remote_server server([&](auto s) { wire += s; });
    auto read = [&](std::string const &bytes) {
        for (char c : bytes)
            server.receive({&c, 1}, [&](auto span) { plain += span; });
    };
    auto start = [&] {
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
    EXPECT_EQ(plain, other);
}
