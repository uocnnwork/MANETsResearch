#include "dpcr-pending-queue.h"

#include <ns3/log.h>
#include <ns3/simulator.h>
#include <algorithm>

NS_LOG_COMPONENT_DEFINE("DpcrPendingQueue");

namespace ns3
{
namespace dpcr
{

DpcrPendingQueue::DpcrPendingQueue(size_t maxSize)
    : m_maxSize(maxSize)
{
}

void
DpcrPendingQueue::Enqueue(const PendingQueueEntry& entry)
{
    // Evict entry cũ nhất nếu đầy (FIFO)
    if (m_queue.size() >= m_maxSize)
    {
        NS_LOG_DEBUG("DpcrPendingQueue: queue full, evicting oldest entry");
        m_queue.pop_front();
    }

    m_queue.push_back(entry);
}

bool
DpcrPendingQueue::Dequeue(Ipv4Address destId, PendingQueueEntry& out)
{
    for (auto it = m_queue.begin(); it != m_queue.end(); ++it)
    {
        if (it->destId == destId)
        {
            out = *it;
            m_queue.erase(it);
            return true;
        }
    }
    return false;
}

bool
DpcrPendingQueue::Contains(Ipv4Address destId) const
{
    for (const auto& entry : m_queue)
    {
        if (entry.destId == destId)
        {
            return true;
        }
    }
    return false;
}

size_t
DpcrPendingQueue::Size() const
{
    return m_queue.size();
}

std::vector<Ipv4Address>
DpcrPendingQueue::GetPendingDestinations() const
{
    std::vector<Ipv4Address> result;
    for (const auto& entry : m_queue)
    {
        if (std::find(result.begin(), result.end(), entry.destId) == result.end())
        {
            result.push_back(entry.destId);
        }
    }
    return result;
}

void
DpcrPendingQueue::MarkWaitingNewCycle()
{
    for (auto& entry : m_queue)
    {
        entry.waitingNewCycle = true;
    }
}

std::vector<uint64_t>
DpcrPendingQueue::PruneExpiredEntries(uint32_t maxRetry)
{
    std::vector<uint64_t> droppedUids;
    auto it = m_queue.begin();
    while (it != m_queue.end())
    {
        if (it->waitingNewCycle)
        {
            it->cycleRetryCount++;
            if (it->cycleRetryCount >= maxRetry)
            {
                // Da thu gui lai du so chu ky ma van khong co route → xoa
                if (it->payload)
                    droppedUids.push_back(it->payload->GetUid());
                it = m_queue.erase(it);
                continue;
            }
        }
        ++it;
    }
    return droppedUids;
}

} // namespace dpcr
} // namespace ns3
