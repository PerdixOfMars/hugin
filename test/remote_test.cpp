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
