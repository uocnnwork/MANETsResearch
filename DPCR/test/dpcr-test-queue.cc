// Feature: dpcr-ns3-simulation, Property 4: PendingQueue ID-based Overwrite
//
// Deterministic unit tests (no rapidcheck).
// Validates: Requirements 8.7, 9.4, 14.4

#include "../dpcr-pending-queue.h"

#include <ns3/packet.h>
#include <ns3/ptr.h>
#include <ns3/nstime.h>

#include <iostream>

using namespace ns3;
using namespace ns3::dpcr;

// ─── TestMultiplePacketsPerDestination ───────────────────────────────────────
// Enqueue two entries with same Dest_ID → Size()==2, Dequeue returns both in FIFO order
static bool
TestMultiplePacketsPerDestination()
{
    DpcrPendingQueue q(10);
    Ipv4Address dst("10.0.0.1");

    Ptr<Packet> pkt1 = Create<Packet>(100);
    Ptr<Packet> pkt2 = Create<Packet>(200);

    PendingQueueEntry e1(dst, pkt1, Seconds(1.0));
    PendingQueueEntry e2(dst, pkt2, Seconds(2.0));

    q.Enqueue(e1);

    if (q.Size() != 1)
    {
        std::cerr << "FAIL: Size after first enqueue should be 1, got " << q.Size() << "\n";
        return false;
    }

    q.Enqueue(e2); // should NOT overwrite

    if (q.Size() != 2)
    {
        std::cerr << "FAIL: Size after second enqueue should be 2, got " << q.Size() << "\n";
        return false;
    }

    PendingQueueEntry out1, out2;
    bool dequeued1 = q.Dequeue(dst, out1);
    bool dequeued2 = q.Dequeue(dst, out2);

    if (!dequeued1 || !dequeued2)
    {
        std::cerr << "FAIL: Dequeue returned false\n";
        return false;
    }

    if (out1.payload != pkt1 || out2.payload != pkt2)
    {
        std::cerr << "FAIL: Dequeued payload does not match expected FIFO order\n";
        return false;
    }

    if (q.Size() != 0)
    {
        std::cerr << "FAIL: Size after dequeue should be 0, got " << q.Size() << "\n";
        return false;
    }

    return true;
}

// ─── Contains() ──────────────────────────────────────────────────────────────
static bool
TestContains()
{
    DpcrPendingQueue q(10);
    Ipv4Address dst1("10.0.0.1");
    Ipv4Address dst2("10.0.0.2");

    q.Enqueue(PendingQueueEntry(dst1, Create<Packet>(10), Seconds(1.0)));

    if (!q.Contains(dst1))
    {
        std::cerr << "FAIL: Contains returned false for enqueued entry\n";
        return false;
    }

    if (q.Contains(dst2))
    {
        std::cerr << "FAIL: Contains returned true for non-existent entry\n";
        return false;
    }

    PendingQueueEntry out;
    q.Dequeue(dst1, out);

    if (q.Contains(dst1))
    {
        std::cerr << "FAIL: Contains returned true after Dequeue\n";
        return false;
    }

    return true;
}

// ─── LRU Eviction: queue full with new Dest_ID → oldest evicted ──────────────
static bool
TestLruEviction()
{
    const size_t maxSize = 3;
    DpcrPendingQueue q(maxSize);

    Ipv4Address dst1("10.1.0.1");
    Ipv4Address dst2("10.1.0.2");
    Ipv4Address dst3("10.1.0.3");
    Ipv4Address dst4("10.1.0.4"); // will cause eviction

    // Enqueue 3 entries; oldest = dst1 (timestamp=1.0)
    q.Enqueue(PendingQueueEntry(dst1, Create<Packet>(1), Seconds(1.0)));
    q.Enqueue(PendingQueueEntry(dst2, Create<Packet>(2), Seconds(2.0)));
    q.Enqueue(PendingQueueEntry(dst3, Create<Packet>(3), Seconds(3.0)));

    if (q.Size() != 3)
    {
        std::cerr << "FAIL: LRU eviction setup: expected size 3, got " << q.Size() << "\n";
        return false;
    }

    // Add a 4th entry with a new Dest_ID → dst1 (oldest) should be evicted
    q.Enqueue(PendingQueueEntry(dst4, Create<Packet>(4), Seconds(4.0)));

    if (q.Size() != maxSize)
    {
        std::cerr << "FAIL: LRU eviction: expected size " << maxSize
                  << " after eviction, got " << q.Size() << "\n";
        return false;
    }

    if (q.Contains(dst1))
    {
        std::cerr << "FAIL: LRU eviction: dst1 (oldest) should have been evicted\n";
        return false;
    }

    if (!q.Contains(dst2) || !q.Contains(dst3) || !q.Contains(dst4))
    {
        std::cerr << "FAIL: LRU eviction: newer entries should still be present\n";
        return false;
    }

    return true;
}

// ─── maxSize=2, enqueue 3 different Dest_IDs ──────────────────────────────────
static bool
TestMaxSizeTwo()
{
    DpcrPendingQueue q(2);

    Ipv4Address a("192.168.0.1");
    Ipv4Address b("192.168.0.2");
    Ipv4Address c("192.168.0.3");

    q.Enqueue(PendingQueueEntry(a, Create<Packet>(10), Seconds(1.0)));
    q.Enqueue(PendingQueueEntry(b, Create<Packet>(20), Seconds(2.0)));
    // 3rd: c is new, evicts a (oldest)
    q.Enqueue(PendingQueueEntry(c, Create<Packet>(30), Seconds(3.0)));

    if (q.Size() != 2)
    {
        std::cerr << "FAIL: TestMaxSizeTwo: expected Size()==2, got " << q.Size() << "\n";
        return false;
    }

    if (q.Contains(a))
    {
        std::cerr << "FAIL: TestMaxSizeTwo: 'a' (oldest) should have been evicted\n";
        return false;
    }

    if (!q.Contains(b) || !q.Contains(c))
    {
        std::cerr << "FAIL: TestMaxSizeTwo: 'b' and 'c' should be present\n";
        return false;
    }

    return true;
}

// ─── MarkWaitingNewCycle ──────────────────────────────────────────────────────
static bool
TestMarkWaitingNewCycle()
{
    DpcrPendingQueue q(10);
    Ipv4Address dst1("10.9.0.1");
    Ipv4Address dst2("10.9.0.2");

    q.Enqueue(PendingQueueEntry(dst1, Create<Packet>(5), Seconds(1.0)));
    q.Enqueue(PendingQueueEntry(dst2, Create<Packet>(5), Seconds(2.0)));

    // Before mark: waitingNewCycle should be false
    // (entries were constructed without setting that flag)
    q.MarkWaitingNewCycle();

    // After mark, dequeue and check flag
    PendingQueueEntry out1, out2;
    q.Dequeue(dst1, out1);
    q.Dequeue(dst2, out2);

    if (!out1.waitingNewCycle || !out2.waitingNewCycle)
    {
        std::cerr << "FAIL: MarkWaitingNewCycle did not set flag on entries\n";
        return false;
    }

    return true;
}

// ─── Dequeue non-existent ────────────────────────────────────────────────────
static bool
TestDequeueNonExistent()
{
    DpcrPendingQueue q(10);
    Ipv4Address dst("10.3.3.3");

    PendingQueueEntry out;
    bool result = q.Dequeue(dst, out);
    if (result)
    {
        std::cerr << "FAIL: Dequeue returned true for non-existent entry\n";
        return false;
    }
    return true;
}

// ─── main ─────────────────────────────────────────────────────────────────────
int
main()
{
    bool ok = true;

    ok &= TestMultiplePacketsPerDestination();
    ok &= TestContains();
    ok &= TestLruEviction();
    ok &= TestMaxSizeTwo();
    ok &= TestMarkWaitingNewCycle();
    ok &= TestDequeueNonExistent();

    if (ok)
    {
        std::cout << "PASS\n";
        return 0;
    }
    return 1;
}
