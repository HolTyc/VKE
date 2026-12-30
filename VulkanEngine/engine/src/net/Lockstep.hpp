#pragma once

// Tests with several players: one process per player, all moved forward
// together. Before every step each player hands its packets to the test
// runner and waits. Once all of them have, the runner answers with the packets
// that arrive in this step, after adding delay and loss from a fixed seed.

#include "vke/NetTransport.hpp"

#include <deque>
#include <random>
#include <string>
#include <vector>

namespace vke::net {

struct Packet {
    NetAddress from, to;
    std::string data;
};

// One message between a player process and the runner.
struct Frame {
    enum Kind : uint8_t {
        Step,    // player: ready for the next step.  runner: take it
        Done,    // player: the test body has ended.   runner: everyone's has, stop
        Failed,  // player: `text` went wrong.         runner: another player failed, stop
    } kind = Step;
    std::string text;
    std::vector<Packet> packets;
};

// Both block, and return false when the other side is gone.
bool writeFrame(int fd, const Frame& frame);
bool readFrame(int fd, Frame& frame);

// Every player has an address of its own: 10.0.0.1 is player 0.
uint32_t playerAddress(int player);
int playerAt(uint32_t ip); // -1 for anything else

// Decides which packets arrive, and when. The result depends only on the
// packets and the options.
class Wire {
public:
    // Delay of one trip in milliseconds, loss in percent.
    Wire(int players, double delay, double loss, uint32_t seed);
    void send(Packet packet);
    // Moves on by one step and returns what reaches each player.
    std::vector<std::vector<Packet>> step();

private:
    struct Flying {
        int tick;
        Packet packet;
    };
    int players_, delay_, tick_ = 0;
    uint32_t loss_; // out of 2^32 - 1
    std::mt19937 random_;
    std::deque<Flying> flying_;
};

// The side of a player. Without a runner (socket < 0) packets go nowhere.
class LockstepTransport final : public NetTransport {
public:
    LockstepTransport(int player, int socket) : player_(player), socket_(socket) {}

    // Waits for the other players and moves the clock on by one step, unless
    // the answer is Done or Failed: then the test is over.
    Frame::Kind step(bool bodyEnded);
    void fail(const std::string& why);
    // From now on nothing gets through in either direction, like a pulled cable.
    void cut() { cut_ = true; }

    double now() const override { return 1000 + ticks_ / 60.; }
    uint32_t newPin() override { return 123456; }
    bool open(bool host) override;
    void close() override { port_ = 0; }
    bool isOpen() const override { return port_ != 0; }
    void send(const NetAddress& to, const std::string& packet) override;
    void broadcast(const std::string& packet) override;
    bool receive(NetAddress& from, std::string& packet) override;
    // Any name leads to player 0.
    bool resolve(const std::string& name, uint16_t defaultPort, NetAddress& out) override;

private:
    int player_, socket_, ticks_ = 0, opened_ = 0;
    uint16_t port_ = 0;
    bool cut_ = false;
    std::vector<Packet> sent_;
    std::deque<Packet> arrived_;
};

} // namespace vke::net
