#include "dpcr-packet.h"

#include <ns3/log.h>

NS_LOG_COMPONENT_DEFINE("DpcrPacket");

namespace ns3
{
namespace dpcr
{

// ─── DpcrHeader ──────────────────────────────────────────────────────────────

DpcrHeader::DpcrHeader(MessageType type, uint16_t senderId, uint16_t targetId)
    : m_type(type), m_senderId(senderId), m_targetId(targetId)
{
}

TypeId
DpcrHeader::GetTypeId()
{
    static TypeId tid = TypeId("ns3::dpcr::DpcrHeader")
                            .SetParent<Header>()
                            .SetGroupName("Dpcr")
                            .AddConstructor<DpcrHeader>();
    return tid;
}

TypeId
DpcrHeader::GetInstanceTypeId() const
{
    return GetTypeId();
}

uint32_t
DpcrHeader::GetSerializedSize() const
{
    return 5; // 1 (type) + 2 (senderId) + 2 (targetId)
}

void
DpcrHeader::Serialize(Buffer::Iterator start) const
{
    start.WriteU8(static_cast<uint8_t>(m_type));
    start.WriteHtonU16(m_senderId);
    start.WriteHtonU16(m_targetId);
}

uint32_t
DpcrHeader::Deserialize(Buffer::Iterator start)
{
    m_type     = static_cast<MessageType>(start.ReadU8());
    m_senderId = start.ReadNtohU16();
    m_targetId = start.ReadNtohU16();
    return GetSerializedSize();
}

void
DpcrHeader::Print(std::ostream& os) const
{
    os << "DpcrHeader [type=" << static_cast<int>(m_type)
       << " sender=" << m_senderId
       << " target=" << m_targetId << "]";
}

bool
DpcrHeader::IsValid() const
{
    uint8_t t = static_cast<uint8_t>(m_type);
    return t >= 0x01 && t <= 0x07;
}

bool
DpcrHeader::operator==(const DpcrHeader& o) const
{
    return m_type == o.m_type && m_senderId == o.m_senderId && m_targetId == o.m_targetId;
}

// ─── RreqExtHeader ───────────────────────────────────────────────────────────

TypeId
RreqExtHeader::GetTypeId()
{
    static TypeId tid = TypeId("ns3::dpcr::RreqExtHeader")
                            .SetParent<Header>()
                            .SetGroupName("Dpcr")
                            .AddConstructor<RreqExtHeader>();
    return tid;
}

TypeId
RreqExtHeader::GetInstanceTypeId() const
{
    return GetTypeId();
}

uint32_t
RreqExtHeader::GetSerializedSize() const
{
    return 5; // 4 (rreqId) + 1 (hopCount)
}

void
RreqExtHeader::Serialize(Buffer::Iterator start) const
{
    start.WriteHtonU32(rreqId);
    start.WriteU8(hopCount);
}

uint32_t
RreqExtHeader::Deserialize(Buffer::Iterator start)
{
    rreqId   = start.ReadNtohU32();
    hopCount = start.ReadU8();
    return GetSerializedSize();
}

void
RreqExtHeader::Print(std::ostream& os) const
{
    os << "RreqExt [rreqId=" << rreqId << " hop=" << static_cast<int>(hopCount) << "]";
}

// ─── RrepExtHeader ───────────────────────────────────────────────────────────

TypeId
RrepExtHeader::GetTypeId()
{
    static TypeId tid = TypeId("ns3::dpcr::RrepExtHeader")
                            .SetParent<Header>()
                            .SetGroupName("Dpcr")
                            .AddConstructor<RrepExtHeader>();
    return tid;
}

TypeId
RrepExtHeader::GetInstanceTypeId() const
{
    return GetTypeId();
}

uint32_t
RrepExtHeader::GetSerializedSize() const
{
    return 1; // 1 (hopCount)
}

void
RrepExtHeader::Serialize(Buffer::Iterator start) const
{
    start.WriteU8(hopCount);
}

uint32_t
RrepExtHeader::Deserialize(Buffer::Iterator start)
{
    hopCount = start.ReadU8();
    return GetSerializedSize();
}

void
RrepExtHeader::Print(std::ostream& os) const
{
    os << "RrepExt [hop=" << static_cast<int>(hopCount) << "]";
}

} // namespace dpcr
} // namespace ns3
