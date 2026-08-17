// Feature: dpcr-ns3-simulation, Property 5: Hard Flush clears RoutingTable
//
// Deterministic unit tests (no rapidcheck).
// Validates: Requirements 5.1, 5.4, 14.5

#include "../dpcr-routing-table.h"

#include <iostream>

using namespace ns3;
using namespace ns3::dpcr;

// ─── Property 5: Flush() → Size() == 0 ───────────────────────────────────────
static bool
TestP5FlushClearsTable()
{
    DpcrRoutingTable table;

    // Add several entries
    table.AddEntry({Ipv4Address("10.0.0.1"), Ipv4Address("10.0.0.2"), 1});
    table.AddEntry({Ipv4Address("10.0.0.3"), Ipv4Address("10.0.0.4"), 2});
    table.AddEntry({Ipv4Address("10.0.0.5"), Ipv4Address("10.0.0.6"), 3});
    table.AddEntry({Ipv4Address("10.0.0.7"), Ipv4Address("10.0.0.8"), 4});
    table.AddEntry({Ipv4Address("10.0.0.9"), Ipv4Address("10.0.0.10"), 5});

    if (table.Size() != 5)
    {
        std::cerr << "FAIL: P5 expected Size()==5 before flush, got " << table.Size() << "\n";
        return false;
    }

    table.Flush();

    if (table.Size() != 0)
    {
        std::cerr << "FAIL: P5 Size() != 0 after Flush(), got " << table.Size() << "\n";
        return false;
    }

    // Also verify LookupRoute returns false after flush
    RoutingTableEntry e;
    if (table.LookupRoute(Ipv4Address("10.0.0.1"), e))
    {
        std::cerr << "FAIL: P5 LookupRoute succeeded after Flush()\n";
        return false;
    }

    return true;
}

// ─── Flush() returns correct count ────────────────────────────────────────────
static bool
TestFlushReturnCount()
{
    DpcrRoutingTable table;
    table.AddEntry({Ipv4Address("10.1.0.1"), Ipv4Address("10.1.0.2"), 1});
    table.AddEntry({Ipv4Address("10.1.0.3"), Ipv4Address("10.1.0.4"), 2});
    table.AddEntry({Ipv4Address("10.1.0.5"), Ipv4Address("10.1.0.6"), 3});

    size_t deleted = table.Flush();
    if (deleted != 3)
    {
        std::cerr << "FAIL: Flush() returned " << deleted << " expected 3\n";
        return false;
    }

    // Flush on empty table returns 0
    deleted = table.Flush();
    if (deleted != 0)
    {
        std::cerr << "FAIL: Flush() on empty table returned " << deleted << " expected 0\n";
        return false;
    }

    return true;
}

// ─── DeleteEntriesVia ─────────────────────────────────────────────────────────
static bool
TestDeleteEntriesVia()
{
    DpcrRoutingTable table;
    Ipv4Address hopA("10.0.0.100");
    Ipv4Address hopB("10.0.0.200");

    // 2 entries via hopA, 1 via hopB
    table.AddEntry({Ipv4Address("10.0.1.1"), hopA, 1});
    table.AddEntry({Ipv4Address("10.0.1.2"), hopA, 2});
    table.AddEntry({Ipv4Address("10.0.1.3"), hopB, 1});

    if (table.Size() != 3)
    {
        std::cerr << "FAIL: TestDeleteEntriesVia setup: expected 3 entries, got "
                  << table.Size() << "\n";
        return false;
    }

    table.DeleteEntriesVia(hopA);

    if (table.Size() != 1)
    {
        std::cerr << "FAIL: DeleteEntriesVia(A): expected Size()==1, got " << table.Size() << "\n";
        return false;
    }

    // The remaining entry should be the one via hopB
    RoutingTableEntry e;
    if (!table.LookupRoute(Ipv4Address("10.0.1.3"), e))
    {
        std::cerr << "FAIL: DeleteEntriesVia(A): entry via hopB should still exist\n";
        return false;
    }

    if (table.LookupRoute(Ipv4Address("10.0.1.1"), e) ||
        table.LookupRoute(Ipv4Address("10.0.1.2"), e))
    {
        std::cerr << "FAIL: DeleteEntriesVia(A): entries via hopA should be deleted\n";
        return false;
    }

    return true;
}

// ─── AddEntry: better hop count overwrites, worse does not ───────────────────
static bool
TestAddEntryHopUpdate()
{
    DpcrRoutingTable table;
    Ipv4Address dst("10.5.5.5");
    Ipv4Address nh1("10.5.5.1");
    Ipv4Address nh2("10.5.5.2");

    // First insert
    table.AddEntry({dst, nh1, 5});
    RoutingTableEntry e;
    table.LookupRoute(dst, e);
    if (e.hopCount != 5 || !(e.nextHopId == nh1))
    {
        std::cerr << "FAIL: AddEntry initial insert wrong\n";
        return false;
    }

    // Better hop count: should overwrite
    bool updated = table.AddEntry({dst, nh2, 3});
    if (!updated)
    {
        std::cerr << "FAIL: AddEntry should return true when hop improves\n";
        return false;
    }
    table.LookupRoute(dst, e);
    if (e.hopCount != 3 || !(e.nextHopId == nh2))
    {
        std::cerr << "FAIL: AddEntry did not update to better hop\n";
        return false;
    }

    // Worse hop count: should NOT overwrite
    bool notUpdated = table.AddEntry({dst, nh1, 10});
    if (notUpdated)
    {
        std::cerr << "FAIL: AddEntry returned true for worse hop count\n";
        return false;
    }
    table.LookupRoute(dst, e);
    if (e.hopCount != 3)
    {
        std::cerr << "FAIL: AddEntry overwrote entry with worse hop count\n";
        return false;
    }

    return true;
}

// ─── DeleteEntry ──────────────────────────────────────────────────────────────
static bool
TestDeleteEntry()
{
    DpcrRoutingTable table;
    Ipv4Address dst("10.2.2.2");

    table.AddEntry({dst, Ipv4Address("10.2.2.1"), 1});
    if (table.Size() != 1)
    {
        std::cerr << "FAIL: TestDeleteEntry setup failed\n";
        return false;
    }

    bool removed = table.DeleteEntry(dst);
    if (!removed || table.Size() != 0)
    {
        std::cerr << "FAIL: DeleteEntry did not remove entry\n";
        return false;
    }

    // Delete non-existent entry
    bool notRemoved = table.DeleteEntry(dst);
    if (notRemoved)
    {
        std::cerr << "FAIL: DeleteEntry returned true for non-existent entry\n";
        return false;
    }

    return true;
}

// ─── main ─────────────────────────────────────────────────────────────────────
int
main()
{
    bool ok = true;

    ok &= TestP5FlushClearsTable();
    ok &= TestFlushReturnCount();
    ok &= TestDeleteEntriesVia();
    ok &= TestAddEntryHopUpdate();
    ok &= TestDeleteEntry();

    if (ok)
    {
        std::cout << "PASS\n";
        return 0;
    }
    return 1;
}
