#pragma once
#include "ui.hpp"
#include <memory>

// One independent stream decoder, history and viewport per serial port.
class Plot {
    struct State;
    std::unique_ptr<State> state;
public:
    Plot();
    ~Plot();
    Plot(Plot&&) noexcept;
    Plot& operator=(Plot&&) noexcept;
    void init(const J& saved);
    void push(const Packet&);
    void clear();
    J settings() const;
    void draw(UI&, R);
    size_t sampleCount() const;
    size_t channelCount() const;
    std::string csv() const;
};
