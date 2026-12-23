#pragma once
#include "ui.hpp"
#include <memory>

// A decoder per port. Generating or inspecting a frame never opens a device.
class Protocol {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    Protocol();
    ~Protocol();
    Protocol(Protocol&&) noexcept;
    Protocol& operator=(Protocol&&) noexcept;
    void init(const J& saved);
    void push(const Packet& data);
    void clear();
    bool waiting() const;
    size_t frameCount() const;
    std::string csv() const;
    void dismiss();
    J settings() const;
    void draw(UI&, R);
    static Bytes buildQuery(int id, int fn, int start, int count);
};
