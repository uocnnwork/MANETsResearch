#pragma once

#include <ns3/ipv4-address.h>
#include <ns3/output-stream-wrapper.h>
#include <ns3/ptr.h>

#include <cstdint>
#include <map>
#include <vector>

namespace ns3
{
namespace dpcr
{

/**
 * \brief Một entry trong bảng định tuyến DPCR.
 *
 * Không có trường TTL riêng — dọn dẹp thông qua Hard Flush (Yêu cầu 5.4, 9.1).
 */
struct RoutingTableEntry
{
    Ipv4Address destId;    ///< Địa chỉ IP đích
    Ipv4Address nextHopId; ///< Địa chỉ IP next hop
    uint8_t     hopCount;  ///< Số hop tới đích

    RoutingTableEntry() : hopCount(0) {}
    RoutingTableEntry(Ipv4Address dest, Ipv4Address nextHop, uint8_t hops)
        : destId(dest), nextHopId(nextHop), hopCount(hops)
    {
    }

    bool operator==(const RoutingTableEntry& o) const
    {
        return destId == o.destId && nextHopId == o.nextHopId && hopCount == o.hopCount;
    }
};

/**
 * \brief Bảng định tuyến DPCR.
 *
 * Backing store: std::map<Ipv4Address, RoutingTableEntry>.
 */
class DpcrRoutingTable
{
  public:
    DpcrRoutingTable() = default;

    /// Thêm hoặc cập nhật entry (cập nhật nếu hopCount mới tốt hơn).
    bool AddEntry(const RoutingTableEntry& entry);

    /// Tìm kiếm entry theo địa chỉ đích.
    bool LookupRoute(Ipv4Address dst, RoutingTableEntry& entry) const;

    /// Xóa entry theo địa chỉ đích.
    bool DeleteEntry(Ipv4Address dst);

    /// Xóa tất cả entry đi qua nextHop (khi liên kết đứt).
    void DeleteEntriesVia(Ipv4Address nextHop);

    /// Trả về danh sách địa chỉ đích có next-hop = nextHop (không xóa).
    std::vector<Ipv4Address> GetDestinationsVia(Ipv4Address nextHop) const;

    /// Hard Flush: xóa toàn bộ, trả về số entry đã xóa.
    size_t Flush();

    /// Kích thước hiện tại.
    size_t Size() const;

    /// In ra stream (phục vụ PrintRoutingTable).
    void Print(Ptr<OutputStreamWrapper> stream) const;

  private:
    std::map<Ipv4Address, RoutingTableEntry> m_table;
};

} // namespace dpcr
} // namespace ns3
