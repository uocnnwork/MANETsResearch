#pragma once

#include <ns3/header.h>
#include <ns3/type-id.h>

#include <cstdint>
#include <ostream>

namespace ns3
{
namespace dpcr
{

/**
 * \brief Loại gói tin DPCR.
 *
 * Byte 0 của DpcrHeader (Frame_Type).
 */
enum class MessageType : uint8_t
{
    SETUP_GO   = 0x01, ///< Phát sóng vai trò Group Owner
    SETUP_GM   = 0x02, ///< Đăng ký thành viên GM
    RREQ       = 0x03, ///< Route Request
    RREP       = 0x04, ///< Route Reply
    RERR       = 0x05, ///< Route Error
    LOCAL_RREQ = 0x06, ///< Local Repair Request (TTL=1)
    LOCAL_RREP = 0x07, ///< Local Repair Reply
};

/**
 * \brief Header 5 byte chung cho tất cả gói DPCR.
 *
 * Layout (Big-Endian):
 *   Byte 0     : Frame_Type  (uint8_t)
 *   Bytes 1–2  : Sender_ID   (uint16_t, big-endian)
 *   Bytes 3–4  : Target_ID   (uint16_t, big-endian)
 */
class DpcrHeader : public Header
{
  public:
    DpcrHeader() = default;
    DpcrHeader(MessageType type, uint16_t senderId, uint16_t targetId);

    static TypeId GetTypeId();
    TypeId         GetInstanceTypeId() const override;

    // ns3::Header interface
    uint32_t GetSerializedSize() const override;
    void     Serialize(Buffer::Iterator start) const override;
    uint32_t Deserialize(Buffer::Iterator start) override;
    void     Print(std::ostream& os) const override;

    // Accessors
    MessageType GetType()     const { return m_type; }
    uint16_t    GetSenderId() const { return m_senderId; }
    uint16_t    GetTargetId() const { return m_targetId; }

    void SetType(MessageType t)   { m_type = t; }
    void SetSenderId(uint16_t id) { m_senderId = id; }
    void SetTargetId(uint16_t id) { m_targetId = id; }

    /// Trả về true nếu m_type thuộc tập hợp MessageType hợp lệ.
    bool IsValid() const;

    bool operator==(const DpcrHeader& o) const;

  private:
    MessageType m_type{MessageType::RREQ};
    uint16_t    m_senderId{0};
    uint16_t    m_targetId{0};
};

// ─── Extension headers ──────────────────────────────────────────────────────

/**
 * \brief Extension header cho RREQ / LOCAL_RREQ.
 * Ghép vào packet ngay sau DpcrHeader.
 */
struct RreqExtHeader : public Header
{
    uint32_t rreqId{0};    ///< RREQ sequence ID
    uint8_t  hopCount{0};  ///< Hop count hiện tại

    static TypeId GetTypeId();
    TypeId         GetInstanceTypeId() const override;
    uint32_t       GetSerializedSize() const override;
    void           Serialize(Buffer::Iterator start) const override;
    uint32_t       Deserialize(Buffer::Iterator start) override;
    void           Print(std::ostream& os) const override;

    bool operator==(const RreqExtHeader& o) const
    {
        return rreqId == o.rreqId && hopCount == o.hopCount;
    }
};

/**
 * \brief Extension header cho RREP / LOCAL_RREP.
 */
struct RrepExtHeader : public Header
{
    uint8_t hopCount{0};  ///< Số hop từ đích về nguồn

    static TypeId GetTypeId();
    TypeId         GetInstanceTypeId() const override;
    uint32_t       GetSerializedSize() const override;
    void           Serialize(Buffer::Iterator start) const override;
    uint32_t       Deserialize(Buffer::Iterator start) override;
    void           Print(std::ostream& os) const override;

    bool operator==(const RrepExtHeader& o) const
    {
        return hopCount == o.hopCount;
    }
};

} // namespace dpcr
} // namespace ns3
