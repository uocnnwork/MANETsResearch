# DPCR — Distributed Probabilistic Clustering Routing Protocol
# NS3 3.41 scratch build configuration

set(DPCR_BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})

# ─── Shared DPCR source files (no main) ────────────────────────────────────
set(DPCR_SOURCES
    ${DPCR_BASE_DIR}/dpcr-packet.cc
    ${DPCR_BASE_DIR}/dpcr-routing-table.cc
    ${DPCR_BASE_DIR}/dpcr-pending-queue.cc
    ${DPCR_BASE_DIR}/dpcr-routing-protocol.cc
    ${DPCR_BASE_DIR}/metrics-collector.cc
)

# ─── Common NS3 libraries ──────────────────────────────────────────────────
set(DPCR_LIBS
    ${libcore}
    ${libnetwork}
    ${libinternet}
    ${libwifi}
    ${libmobility}
    ${libaodv}
    ${libapplications}
    ${libflow-monitor}
)

# ─── Simulation executables ────────────────────────────────────────────────

# Kich ban mang tinh: grid topology, node co dinh
build_exec(
    EXECNAME dpcr-static
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/example/dpcr-static.cc
        ${DPCR_SOURCES}
    LIBRARIES_TO_LINK
        ${DPCR_LIBS}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/
)
target_include_directories(scratch_DPCR_dpcr-static PRIVATE ${DPCR_BASE_DIR})

# Kich ban mang dong: random waypoint mobility
build_exec(
    EXECNAME dpcr-mobility
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/example/dpcr-mobility.cc
        ${DPCR_SOURCES}
    LIBRARIES_TO_LINK
        ${DPCR_LIBS}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/
)
target_include_directories(scratch_DPCR_dpcr-mobility PRIVATE ${DPCR_BASE_DIR})

# ─── Test executables ──────────────────────────────────────────────────────

# P1 + P2: DpcrHeader round-trip and size property
build_exec(
    EXECNAME dpcr-test-header
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/test/dpcr-test-header.cc
        ${DPCR_BASE_DIR}/dpcr-packet.cc
    LIBRARIES_TO_LINK
        ${libcore}
        ${libnetwork}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/test/
)

# P4: PendingQueue ID-based overwrite
build_exec(
    EXECNAME dpcr-test-queue
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/test/dpcr-test-queue.cc
        ${DPCR_BASE_DIR}/dpcr-pending-queue.cc
    LIBRARIES_TO_LINK
        ${libcore}
        ${libnetwork}
        ${libinternet}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/test/
)

# P5: Hard Flush clears RoutingTable
build_exec(
    EXECNAME dpcr-test-flush
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/test/dpcr-test-flush.cc
        ${DPCR_BASE_DIR}/dpcr-routing-table.cc
    LIBRARIES_TO_LINK
        ${libcore}
        ${libnetwork}
        ${libinternet}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/test/
)

# P3: |V_tx| < |V| when silent GM exists
build_exec(
    EXECNAME dpcr-test-vtx
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/test/dpcr-test-vtx.cc
        ${DPCR_SOURCES}
    LIBRARIES_TO_LINK
        ${DPCR_LIBS}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/test/
)

# P6 + P7: RREQ drop / shorter path overwrite
build_exec(
    EXECNAME dpcr-test-rreq
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/test/dpcr-test-rreq.cc
        ${DPCR_SOURCES}
    LIBRARIES_TO_LINK
        ${DPCR_LIBS}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/test/
)

# P8: GO distribution in [0.1, 0.6] across 100 seeds
build_exec(
    EXECNAME dpcr-test-cluster
    EXECNAME_PREFIX scratch_DPCR_
    SOURCE_FILES
        ${DPCR_BASE_DIR}/test/dpcr-test-cluster.cc
        ${DPCR_SOURCES}
    LIBRARIES_TO_LINK
        ${DPCR_LIBS}
    EXECUTABLE_DIRECTORY_PATH ${CMAKE_OUTPUT_DIRECTORY}/scratch/DPCR/test/
)
