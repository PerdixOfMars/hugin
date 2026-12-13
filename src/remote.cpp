#include <hugin/remote.hpp>

#include <set>
#include <utility>
namespace hugin {
namespace {
using json = nlohmann::json;
using number = std::uint64_t;
constexpr number maximum = 9007199254740991ULL;
constexpr size_t limit = 1048576;
constexpr telnetpp::option_type automation = 198;
number positive(json const &v)
{
    if (!v.is_number_unsigned() || v > maximum) return 0;
    return v.get<number>();
}
json decode(telnetpp::bytes bytes)
{
    if (bytes.empty() || bytes.size() > limit) return nullptr;
    std::string_view data(
        reinterpret_cast<char const *>(bytes.data()), bytes.size());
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
telnetpp::bytes as_bytes(std::string const &text)
{
    return {reinterpret_cast<telnetpp::byte const *>(text.data()), text.size()};
}
}  // namespace
remote_server::remote_server(telnetpp::session &session)
  : server_option(session, automation)
{
    on_state_changed.connect([this] {
        waiting_ = inspect_ = false;
        id_ = 0;
        if (active() && revision_) mark();
    });
}
bool remote_server::send(json msg)
{
    msg["v"] = 1;
    auto payload = msg.dump();
    if (payload.size() > limit) return false;
    write_subnegotiation(as_bytes(payload));
    return true;
}
void remote_server::mark()
{
    send({
        {"type",     "presented"},
        {"revision", revision_  }
    });
}
void remote_server::handle_subnegotiation(telnetpp::bytes bytes)
{
    auto msg = decode(bytes);
    if (!msg.is_object() || msg["type"] != "sync" || !revision_ || waiting_
        || positive(msg["id"]) <= id_ || !msg["inspect"].is_boolean())
    {
        waiting_ = false;
        deactivate();
        return;
    }
    id_ = positive(msg["id"]);
    inspect_ = msg["inspect"];
    waiting_ = true;
}
void remote_server::presented()
{
    if (revision_ == maximum)
    {
        if (active()) deactivate();
        return;
    }
    ++revision_;
    if (active()) mark();
}
bool remote_server::pending() const
{
    return active() && waiting_;
}
bool remote_server::inspecting() const
{
    return pending() && inspect_;
}
void remote_server::complete(json content)
{
    if (!pending()) return;
    json msg = {
        {"type",     "synced" },
        {"id",       id_      },
        {"revision", revision_}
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
    if (!send(std::move(msg))) fail("snapshot-too-large");
    waiting_ = false;
}
void remote_server::fail(std::string_view code)
{
    if (!pending()) return;
    send({
        {"type", "error"          },
        {"id",   id_              },
        {"code", std::string(code)}
    });
    waiting_ = false;
}

remote_client::remote_client(
    telnetpp::session &session, std::function<void(std::string_view)> commit)
  : client_option(session, automation), commit_(std::move(commit))
{
    on_state_changed.connect([this] {
        if (active())
        {
            error_.clear();
            return;
        }
        revision_ = id_ = 0;
        waiting_ = false;
        content_ = nullptr;
        partial_.clear();
        error_ = "Hugin automation refused or disabled";
    });
}
void remote_client::activate()
{
    if (active()) return;
    error_.clear();
    client_option::activate();
}
void remote_client::append(telnetpp::bytes bytes)
{
    partial_.append(bytes.begin(), bytes.end());
}
void remote_client::reject()
{
    partial_.clear();
    content_ = nullptr;
    waiting_ = false;
    error_ = "Invalid Hugin response";
    deactivate();
}
bool remote_client::ready() const
{
    if (!error_.empty()) throw std::runtime_error(error_);
    return active() && revision_ && !waiting_;
}
void remote_client::sync(bool inspect)
{
    if (!ready() || id_ == maximum)
        throw std::logic_error(
            "Cannot synchronise before baseline or previous reply");
    waiting_ = true;
    inspect_ = inspect;
    content_ = nullptr;
    json request = {
        {"type",    "sync" },
        {"v",       1      },
        {"id",      ++id_  },
        {"inspect", inspect}
    };
    write_subnegotiation(as_bytes(request.dump()));
}
json const &remote_client::snapshot() const
{
    if (!ready() || !content_.is_object())
        throw std::logic_error("No inspection");
    return content_;
}

void remote_client::handle_subnegotiation(telnetpp::bytes bytes)
{
    auto msg = decode(bytes);
    if (!msg.is_object()) return reject();
    auto rev = positive(msg["revision"]);
    if (msg["type"] == "presented" && rev > revision_)
    {
        revision_ = rev;
        commit_(partial_);
        partial_.clear();
        return;
    }
    if (!waiting_ || positive(msg["id"]) != id_) return reject();
    if (msg["type"] == "error" && msg["code"].is_string())
    {
        waiting_ = false;
        error_ =
            "Hugin synchronisation failed: " + msg["code"].get<std::string>();
        return;
    }
    if (msg["type"] != "synced" || rev != revision_
        || msg.contains("content") != inspect_
        || (inspect_ && !msg["content"].is_object()))
        return reject();
    if (inspect_) content_ = std::move(msg["content"]);
    waiting_ = false;
}
}  // namespace hugin
