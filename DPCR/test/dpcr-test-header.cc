// Feature: dpcr-ns3-simulation, Property 1: DpcrHeader serialization round-trip
// Feature: dpcr-ns3-simulation, Property 2: GetSerializedSize() == 5
//
// Deterministic unit tests (no rapidcheck).
// Validates: Requirements 13.2, 13.3, 9.2

#include "ns3/buffer.h"
#include "ns3/header.h"

// Include DpcrHeader directly (relative path from test/ up to DPCR/)
#include "../dpcr-packet.h"

#include <cstdint>
#include <iostream>
#include <vector>

using namespace ns3;
using namespace ns3::dpcr;

// ─── helpers ──────────────────────────────────────────────────────────────────

static bool
RoundTrip(MessageType type, uint16_t senderId, uint16_t targetId)
{
    DpcrHeader orig(type, senderId, targetId);

    // Serialize into a buffer
    Buffer buf;
    buf.AddAtStart(orig.GetSerializedSize());
    Buffer::Iterator it = buf.Begin();
    orig.Serialize(it);

    // Deserialize back
    DpcrHeader recovered;
    Buffer::Iterator it2 = buf.Begin();
    recovered.Deserialize(it2);

    return orig == recovered;
}

// ─── Property 1: round-trip ───────────────────────────────────────────────────
static bool
TestP1RoundTrip()
{
    std::vector<MessageType> types = {
        MessageType::SETUP_GO,
        MessageType::SETUP_GM,
        MessageType::RREQ,
        MessageType::RREP,
        MessageType::RERR,
        MessageType::LOCAL_RREQ,
        MessageType::LOCAL_RREP,
    };

    // Cover several senderId/targetId combinations
    std::vector<std::pair<uint16_t, uint16_t>> ids = {
        {0, 0},
        {1, 2},
        {255, 255},
        {0xFFFF, 0xFFFF},
        {0x0100, 0x0200},
        {0xABCD, 0x1234},
    };

    for (auto t : types)
    {
        for (auto [sid, tid] : ids)
        {
            if (!RoundTrip(t, sid, tid))
            {
                std::cerr << "FAIL: P1 round-trip failed for type="
                          << static_cast<int>(t)
                          << " senderId=" << sid
                          << " targetId=" << tid << "\n";
                return false;
            }
        }
    }
    return true;
}

// ─── Property 2: GetSerializedSize() == 5 ────────────────────────────────────
static bool
TestP2SerializedSize()
{
    std::vector<MessageType> types = {
        MessageType::SETUP_GO,
        MessageType::SETUP_GM,
        MessageType::RREQ,
        MessageType::RREP,
        MessageType::RERR,
        MessageType::LOCAL_RREQ,
        MessageType::LOCAL_RREP,
    };

    for (auto t : types)
    {
        DpcrHeader h(t, 0x1234, 0x5678);
        if (h.GetSerializedSize() != 5)
        {
            std::cerr << "FAIL: P2 GetSerializedSize() != 5 for type="
                      << static_cast<int>(t) << "\n";
            return false;
        }
    }
    return true;
}

// ─── IsValid() ────────────────────────────────────────────────────────────────
static bool
TestIsValid()
{
    // Valid: 0x01–0x07
    for (uint8_t v = 0x01; v <= 0x07; ++v)
    {
        DpcrHeader h;
        h.SetType(static_cast<MessageType>(v));
        if (!h.IsValid())
        {
            std::cerr << "FAIL: IsValid() returned false for valid type="
                      << static_cast<int>(v) << "\n";
            return false;
        }
    }

    // Invalid: 0x00
    {
        DpcrHeader h;
        h.SetType(static_cast<MessageType>(0x00));
        if (h.IsValid())
        {
            std::cerr << "FAIL: IsValid() returned true for invalid type=0x00\n";
            return false;
        }
    }

    // Invalid: 0xFF
    {
        DpcrHeader h;
        h.SetType(static_cast<MessageType>(0xFF));
        if (h.IsValid())
        {
            std::cerr << "FAIL: IsValid() returned true for invalid type=0xFF\n";
            return false;
        }
    }

    return true;
}

// ─── Big-endian byte layout verification ─────────────────────────────────────
// Serialized bytes: [type, hi(sender), lo(sender), hi(target), lo(target)]
static bool
TestByteLayout()
{
    DpcrHeader h(MessageType::RREQ, 0x0102, 0x0304);
    Buffer buf;
    buf.AddAtStart(5);
    Buffer::Iterator it = buf.Begin();
    h.Serialize(it);

    Buffer::Iterator r = buf.Begin();
    uint8_t b0 = r.ReadU8();
    uint8_t b1 = r.ReadU8();
    uint8_t b2 = r.ReadU8();
    uint8_t b3 = r.ReadU8();
    uint8_t b4 = r.ReadU8();

    // RREQ = 0x03
    if (b0 != 0x03 || b1 != 0x01 || b2 != 0x02 || b3 != 0x03 || b4 != 0x04)
    {
        std::cerr << "FAIL: TestByteLayout byte values wrong: "
                  << std::hex
                  << (int)b0 << " " << (int)b1 << " " << (int)b2 << " "
                  << (int)b3 << " " << (int)b4 << std::dec << "\n";
        return false;
    }
    return true;
}

// ─── main ─────────────────────────────────────────────────────────────────────
int
main()
{
    bool ok = true;

    ok &= TestP1RoundTrip();
    ok &= TestP2SerializedSize();
    ok &= TestIsValid();
    ok &= TestByteLayout();

    if (ok)
    {
        std::cout << "PASS\n";
        return 0;
    }
    return 1;
}
