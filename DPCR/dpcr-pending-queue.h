#pragma once

#include <ns3/ipv4-address.h>
#include <ns3/ipv4-header.h>
#include <ns3/ipv4-routing-protocol.h>
#include <ns3/nstime.h>
#include <ns3/packet.h>
#include <ns3/ptr.h>

#include <cstdint>
#include <list>
#include <unordered_map>
#include <vector>

namespace ns3
{
namespace dpcr
{

/**
 * \brief Một entry trong hàng đợi gói chờ tuyến.
 */
struct PendingQueueEntry
{
    Ipv4Address  destId;                 ///< Key cho ID-based Overwrite
    Ptr<Packet>  payload;                ///< Dữ liệu đang chờ tuyến (không có IP header)
    Ipv4Header   ipHeader;               ///< IP header gốc (chứa src, dst, protocol)
    Ipv4RoutingProtocol::UnicastForwardCallback ucb; ///< Callback để forward qua IP layer
    Time         timestamp;              ///< Thời điểm enqueue (dùng cho LRU eviction)
    bool         waitingNewCycle{false}; ///< Được đánh dấu khi Hard Flush
    uint32_t     cycleRetryCount{0};     ///< So chu ky da thu gui lai ma van khong co route

    PendingQueueEntry() = default;
    PendingQueueEntry(Ipv4Address dest, Ptr<Packet> pkt, Time ts)
        : destId(dest), payload(pkt), timestamp(ts)
    {
    }
    PendingQueueEntry(Ipv4Address dest,
                      Ptr<Packet> pkt,
                      const Ipv4Header& hdr,
                      const Ipv4RoutingProtocol::UnicastForwardCallback& cb,
                      Time ts)
        : destId(dest), payload(pkt), ipHeader(hdr), ucb(cb), timestamp(ts)
    {
    }
};

/**
 * \brief Hàng đợi gói DPCR chờ tuyến.
 *
 * Chính sách:
 *  - Cùng Dest_ID → ghi đè (ID-based Overwrite, Yêu cầu 8.7).
 *  - Đầy và Dest_ID mới → evict entry cũ nhất theo Timestamp (Yêu cầu 9.5).
 *
 * Backing store: std::list (duy trì thứ tự insertion) +
 *                std::unordered_map<uint32_t, iterator> (index nhanh theo Dest_ID).
 */
class DpcrPendingQueue
{
  public:
    explicit DpcrPendingQueue(size_t maxSize = 10);

    /// Enqueue: overwrite nếu cùng Dest_ID; evict cũ nhất nếu đầy và Dest_ID mới.
    void Enqueue(const PendingQueueEntry& entry);

    /// Lấy và xóa entry theo Dest_ID. Trả về false nếu không tồn tại.
    bool Dequeue(Ipv4Address destId, PendingQueueEntry& out);

    /// Kiểm tra tồn tại entry theo Dest_ID.
    bool Contains(Ipv4Address destId) const;

    /// Kích thước hiện tại.
    size_t Size() const;

    /// Trả về danh sách các destination đang có entry trong queue (không trùng lặp).
    std::vector<Ipv4Address> GetPendingDestinations() const;

    /// Đánh dấu tất cả entry là "chờ chu kỳ mới" (không xóa ngay khi Hard Flush).
    void MarkWaitingNewCycle();
    /// Tang cycleRetryCount cho tat ca entry dang waitingNewCycle.
    /// Xoa entry co cycleRetryCount >= maxRetry.
    /// Tra ve danh sach uid cua cac payload bi xoa (de caller goi OnDataDropped).
    std::vector<uint64_t> PruneExpiredEntries(uint32_t maxRetry = 3);

  private:
    size_t m_maxSize;
    std::list<PendingQueueEntry>                                        m_queue;
    std::unordered_map<uint32_t, std::list<PendingQueueEntry>::iterator> m_index;

    /// Trả về key uint32 từ Ipv4Address để lưu vào unordered_map.
    static uint32_t AddrKey(Ipv4Address addr);
};

} // namespace dpcr
} // namespace ns3
