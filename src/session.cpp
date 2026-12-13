#include <hugin/session.hpp>
#include <munin/window.hpp>
#include <terminalpp/mouse.hpp>
#include <terminalpp/virtual_key.hpp>

#include <utility>

namespace hugin {

node::node(
    nlohmann::json snapshot,
    click_function click,
    terminalpp::point click_position)
  : snapshot_(std::move(snapshot)),
    click_(std::move(click)),
    click_position_(click_position)
{
}

auto node::role() const -> std::string
{
    return snapshot_.value("type", "");
}

auto node::name() const -> std::string
{
    return snapshot_.value("name", "");
}

auto node::raw_json() const -> nlohmann::json const &
{
    return snapshot_;
}

auto node::bounds() const -> terminalpp::rectangle
{
    return {
        click_position(),
        {snapshot_.at("size").at("width").get<terminalpp::coordinate_type>(),
            snapshot_.at("size").at("height").get<terminalpp::coordinate_type>()}
    };
}

void node::click() const
{
    if (click_)
    {
        click_(click_position());
    }
}

auto node::click_position() const -> terminalpp::point
{
    return click_position_;
}

session::session(munin::window &window) : window_(&window)
{
}

session session::from_snapshot(nlohmann::json content)
{
    session result;
    result.content_ = std::move(content);
    return result;
}
void session::send_key(terminalpp::virtual_key const &key) const
{
    if (!window_) throw std::logic_error("Read-only snapshot");
    window_->event(key);
}

void session::send_keys(
    std::initializer_list<terminalpp::virtual_key> keys) const
{
    for (auto const &key : keys)
    {
        send_key(key);
    }
}

void session::send_text(std::string_view text) const
{
    for (auto const ch : text)
    {
        send_key(
            terminalpp::virtual_key{
                static_cast<terminalpp::vk>(ch),
                terminalpp::vk_modifier::none,
                1,
                terminalpp::byte(ch)});
    }
}

auto session::content_snapshot() const -> nlohmann::json
{
    return window_ ? window_->to_json().at("content") : content_;
}

auto session::snapshot_position(nlohmann::json const &snapshot)
    -> terminalpp::point
{
    return {
        snapshot.at("position").at("x").get<terminalpp::coordinate_type>(),
        snapshot.at("position").at("y").get<terminalpp::coordinate_type>()};
}

auto session::make_node(
    nlohmann::json snapshot, terminalpp::point click_position) const -> node
{
    return node{
        std::move(snapshot),
        [window = window_](terminalpp::point const &position) {
            click_at(window, position);
        },
        click_position};
}

void session::click_at(
    munin::window *window_, terminalpp::point const &position)
{
    if (!window_) throw std::logic_error("Read-only snapshot");
    window_->event(
        terminalpp::mouse::event{
            terminalpp::mouse::event_type::left_button_down, position});
    window_->event(
        terminalpp::mouse::event{
            terminalpp::mouse::event_type::button_up, position});
}

}  // namespace hugin
