#include <hugin/remote.hpp>

#include <set>
#include <utility>
namespace hugin {
namespace {
using json = nlohmann::json;
using number = std::uint64_t;
constexpr number maximum = 9007199254740991ULL;
constexpr size_t limit = 1048576;
constexpr auto request = "\xff\xfd\xc6", accept_option = "\xff\xfb\xc6",
               refuse = "\xff\xfc\xc6", stop = "\xff\xfe\xc6";
number positive(json const &v)
{
    if (!v.is_number_unsigned() || v > maximum) return 0;
    return v.get<number>();
}
json decode(std::string const &data)
{
    if (data.find('\0') != std::string::npos) return nullptr;
    std::vector<std::set<std::string>> keys;
    bool valid = true;
    auto obj = json::parse(
        data,
        [&](int, json::parse_event_t event, json &item) {
            if (event == json::parse_event_t::object_start) keys.emplace_back();
            if (event == json::parse_event_t::key
                && !keys.back().insert(item.get<std::string>()).second)
                valid = false;
            if (event == json::parse_event_t::object_end) keys.pop_back();
            return valid;
        },
        false);
    if (!valid || data.starts_with("\xef\xbb\xbf") || !obj.is_object()
        || positive(obj["v"]) != 1 || !obj["type"].is_string())
        return nullptr;
    return obj;
}
// Split only option 198. Other commands, escaped IAC and subnegotiations
// remain encoded for the application's normal Telnet decoder.
class stream
{
    enum class mode
    {
        data,
        command,
        option,
        body,
        escape
    };
    mode state = mode::data;
    std::string header, body;
    bool ours = false, invalid = false;
    void append(char c)
    {
        if (body.size() < limit)
            body += c;
        else
            invalid = true;
    }

public:
    explicit stream(wire_sink sink) : write(std::move(sink))
    {
    }
    wire_sink write;
    number revision = 0, id = 0;
    bool active = false, waiting = false, inspect = false;
    bool send(json msg)
    {
        msg["v"] = 1;
        auto payload = msg.dump();
        if (payload.size() > limit) return false;
        write("\xff\xfa\xc6" + payload + "\xff\xf0");
        return true;
    }
    void read(
        std::string_view bytes,
        wire_sink const &forward,
        auto negotiate,
        auto message)
    {
        std::string plain;
        auto flush = [&] {
            if (!plain.empty())
            {
                forward(plain);
                plain.clear();
            }
        };
        for (char ch : bytes)
        {
            auto b = static_cast<unsigned char>(ch);
            switch (state)
            {
                case mode::data:
                    if (b == 255)
                    {
                        header = ch;
                        state = mode::command;
                    }
                    else
                        plain += ch;
                    break;
                case mode::command:
                    header += ch;
                    if (b >= 250 && b <= 254)
                        state = mode::option;
                    else
                    {
                        plain += header;
                        state = mode::data;
                    }
                    break;
                case mode::option:
                    header += ch;
                    ours = b == 198;
                    if (!ours)
                        plain += header;
                    else
                        flush();
                    if (header[1] == '\xfa')
                    {
                        body.clear();
                        invalid = false;
                        state = mode::body;
                    }
                    else
                    {
                        state = mode::data;
                        if (ours) negotiate(header);
                    }
                    break;
                case mode::body:
                    if (!ours) plain += ch;
                    if (b == 255)
                        state = mode::escape;
                    else if (ours)
                        append(ch);
                    break;
                case mode::escape:
                    if (!ours) plain += ch;
                    if (b == 240)
                    {
                        state = mode::data;
                        if (ours && active)
                            message(invalid ? json(nullptr) : decode(body));
                    }
                    else
                    {
                        state = mode::body;
                        if (ours)
                        {
                            if (b != 255) invalid = true;
                            append(ch);
                        }
                    }
                    break;
            }
        }
        flush();
    }
};
}  // namespace
class remote_server::impl : public stream
{
public:
    using stream::stream;
    void disable()
    {
        active = waiting = inspect = false;
        id = 0;
        write(refuse);
    }
    void mark()
    {
        send({
            {"type",     "presented"},
            {"revision", revision   }
        });
    }
};
remote_server::remote_server(wire_sink write)
  : p_(std::make_unique<impl>(std::move(write)))
{
}
remote_server::~remote_server() = default;
void remote_server::receive(std::string_view data, wire_sink const &forward)
{
    auto &s = *p_;
    s.read(
        data,
        forward,
        [&](auto const &command) {
            if (command == request && !s.active)
            {
                s.active = true;
                s.write(accept_option);
                if (s.revision) s.mark();
            }
            else if (command == stop && s.active)
                s.disable();
            else if (command == accept_option)
                s.write(stop);
        },
        [&](json msg) {
            if (!msg.is_object() || msg["type"] != "sync" || !s.revision
                || s.waiting || positive(msg["id"]) <= s.id
                || !msg["inspect"].is_boolean())
            {
                s.disable();
                return;
            }
            s.id = positive(msg["id"]);
            s.inspect = msg["inspect"];
            s.waiting = true;
        });
}
void remote_server::presented()
{
    if (p_->revision == maximum)
    {
        if (p_->active) p_->disable();
        return;
    }
    ++p_->revision;
    if (p_->active) p_->mark();
}
bool remote_server::pending() const
{
    return p_->waiting;
}
bool remote_server::inspecting() const
{
    return pending() && p_->inspect;
}
void remote_server::complete(json content)
{
    if (!pending()) return;
    json msg = {
        {"type",     "synced"    },
        {"id",       p_->id      },
        {"revision", p_->revision}
    };
    if (inspecting())
    {
        if (!content.is_object())
        {
            fail("inspection-unavailable");
            return;
        }
        msg["content"] = std::move(content);
    }
    if (!p_->send(std::move(msg))) fail("snapshot-too-large");
    p_->waiting = false;
}
void remote_server::fail(std::string_view code)
{
    if (!pending()) return;
    p_->send({
        {"type", "error"          },
        {"id",   p_->id           },
        {"code", std::string(code)}
    });
    p_->waiting = false;
}
class remote_client::impl : public stream
{
public:
    impl(wire_sink sink, wire_sink consumer)
      : stream(std::move(sink)), commit(std::move(consumer))
    {
    }
    wire_sink commit;
    std::string partial;
    json content;
    void reject()
    {
        if (active) write(stop);
        active = waiting = false;
        revision = id = 0;
        partial.clear();
        content = nullptr;
        throw std::runtime_error(
            "Hugin automation refused or invalid response");
    }
};
remote_client::remote_client(wire_sink write, wire_sink commit)
  : p_(std::make_unique<impl>(std::move(write), std::move(commit)))
{
}
remote_client::~remote_client() = default;
void remote_client::start()
{
    p_->write(request);
}
bool remote_client::ready() const
{
    return p_->active && p_->revision && !p_->waiting;
}
void remote_client::sync(bool inspect)
{
    if (!ready() || p_->id == maximum)
        throw std::logic_error(
            "Cannot synchronise before baseline or previous reply");
    p_->waiting = true;
    p_->inspect = inspect;
    p_->content = nullptr;
    p_->send({
        {"type",    "sync"  },
        {"id",      ++p_->id},
        {"inspect", inspect }
    });
}
json const &remote_client::snapshot() const
{
    if (!ready() || !p_->content.is_object())
        throw std::logic_error("No inspection");
    return p_->content;
}
void remote_client::receive(std::string_view data)
{
    auto &s = *p_;
    s.read(
        data,
        [&](auto plain) { s.partial += plain; },
        [&](auto const &command) {
            if (command == accept_option)
                s.active = true;
            else if (command == refuse)
                s.reject();
            else if (command == request)
                s.write(refuse);
        },
        [&](json msg) {
            if (!msg.is_object()) s.reject();
            auto rev = positive(msg["revision"]);
            if (msg["type"] == "presented" && rev > s.revision)
            {
                s.revision = rev;
                s.commit(s.partial);
                s.partial.clear();
                return;
            }
            if (!s.waiting || positive(msg["id"]) != s.id) s.reject();
            if (msg["type"] == "error" && msg["code"].is_string())
            {
                s.waiting = false;
                throw std::runtime_error(
                    "Hugin synchronisation failed: "
                    + msg["code"].get<std::string>());
            }
            if (msg["type"] != "synced" || rev != s.revision
                || msg.contains("content") != s.inspect
                || (s.inspect && !msg["content"].is_object()))
                s.reject();
            if (s.inspect) s.content = std::move(msg["content"]);
            s.waiting = false;
        });
}
}  // namespace hugin
