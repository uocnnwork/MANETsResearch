"""
DPCR Interactive Network Visualizer (v2 — chi tiet broadcast + cluster links)
==============================================================================
Cach dung:
  cd /home/nguyenngocuoc/ns3-workspace/ns-allinone-3.41/ns-3.41

  # Buoc 1: chay simulation va luu log
  NS_LOG="DpcrProtocol=info|prefix_time|prefix_node" \\
    ./ns3 run "scratch/DPCR/dpcr --time=120" \\
    2> dpcr-trace.log

  # Buoc 2: mo visualizer
  python3 scratch/DPCR/visualize/visualize.py dpcr-trace.log \\
    --size 10 --areaX 500 --areaY 500 --radio 150 \\
    --src 0 --dst 9 --step 0.5 --speed 3

Tinh nang moi:
  - Cluster links (GO-GM, GM-NM, GO-GO) hien thi lien tuc suot chu ky
    (dua tren TOPO log tu ComputeNM, khong phai chi tu shadow state)
  - Broadcast arrows: RREQ, SETUP_GO, SETUP_GM ve mui ten rieng den
    tung node thuc su nhan duoc goi (dua tren BCAST_RECV log)
  - Panel thong ke cluster detail: hien so link theo loai, node info
  - Timeline hien thi rieng biet tung loai goi theo mau sac
"""

import re
import sys
import math
import time
import argparse
import numpy as np
import matplotlib
matplotlib.use("TkAgg")
import matplotlib.pyplot as plt
import matplotlib.patches as mpatches
import matplotlib.gridspec as gridspec
from matplotlib.lines import Line2D
from matplotlib.widgets import Slider, Button
import matplotlib.animation as anim_mod
from collections import defaultdict

# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
parser = argparse.ArgumentParser(description="DPCR Interactive Visualizer v2")
parser.add_argument("logfile",               help="NS3 log file (stderr)")
parser.add_argument("--size",    type=int,   default=10)
parser.add_argument("--spacing", type=float, default=100.0,
                    help="Grid spacing (m) — chi dung khi khong co POS log")
parser.add_argument("--step",    type=float, default=0.5,
                    help="Time step moi frame (s)")
parser.add_argument("--speed",   type=float, default=2.0,
                    help="Toc do phat ban dau (frame/s sim)")
parser.add_argument("--radio",   type=float, default=0.0,
                    help="Ban kinh radio range (m), 0=tu tinh")
parser.add_argument("--trail",   type=int,   default=6,
                    help="So frame hien thi duong di (trail)")
parser.add_argument("--areaX",   type=float, default=0.0)
parser.add_argument("--areaY",   type=float, default=0.0)
parser.add_argument("--src",     type=int,   default=0)
parser.add_argument("--dst",     type=int,   default=-1)
parser.add_argument("--bcast-window", type=float, default=1.5,
                    help="Cua so thoi gian hien thi broadcast arrows (s)")
args = parser.parse_args()

N         = args.size
spacing   = args.spacing
SRC_IDX   = args.src
DST_IDX   = args.dst if args.dst >= 0 else (N - 1)
BCAST_WIN = args.bcast_window

# ---------------------------------------------------------------------------
# Regex patterns
# ---------------------------------------------------------------------------
LINE_RE     = re.compile(r"^\+(\d+\.\d+)s\s+(-?\d+)\s+(.+)$")
POS_RE      = re.compile(r"POS node=(\d+) x=([\d.\-]+) y=([\d.\-]+)")
# TOPO: "TOPO node=10.0.0.1 role=0 goList=10.0.0.3,10.0.0.5 gmMembers=10.0.0.2 nmSet="
TOPO_RE     = re.compile(
    r"TOPO node=([\d.]+) role=(\d+) goList=([\d.,]*) gmMembers=([\d.,]*) nmSet=([\d.,]*)")
# BCAST_RECV: "BCAST_RECV SETUP_GO from=10.0.0.1 recver=10.0.0.3"
BCAST_RE    = re.compile(r"BCAST_RECV (\S+) from=([\d.]+) recver=([\d.]+)(?:\s+rreqId=(\d+))?")

# ---------------------------------------------------------------------------
# Helpers (dinh nghia truoc de dung trong parse)
# ---------------------------------------------------------------------------
def _ip_to_idx(addr):
    """Chuyen IP 10.0.0.X thanh node index X-1."""
    try:
        return int(addr.strip().split(".")[-1]) - 1
    except Exception:
        return -1

def addr_to_idx(addr):
    return _ip_to_idx(addr)

def _parse_ip_list(s):
    return {a for a in s.split(",") if a.strip() and a not in ("", "0.0.0.0")}

# ---------------------------------------------------------------------------
# Parse log
# ---------------------------------------------------------------------------
raw_events = []    # (t, nd, msg) — tat ca event tru POS va BCAST
pos_log    = {}    # node_idx -> [(t, x, y)]
bcast_log  = []    # (t, ptype, from_idx, recver_idx, rreqId)
topo_log   = []    # (t, node_idx, role_int, goList_set, gmMembers_set, nmSet_set)

with open(args.logfile) as f:
    for line in f:
        m = LINE_RE.match(line.strip())
        if not m:
            continue
        t   = float(m.group(1))
        nd  = int(m.group(2))
        msg = m.group(3)

        # POS line
        pm = POS_RE.search(msg)
        if pm:
            ni = int(pm.group(1))
            if ni not in pos_log:
                pos_log[ni] = []
            pos_log[ni].append((t, float(pm.group(2)), float(pm.group(3))))
            continue

        # TOPO line — phan tich topology chinh xac tu ComputeNM
        tm = TOPO_RE.search(msg)
        if tm:
            ni   = _ip_to_idx(tm.group(1))
            role = int(tm.group(2))
            topo_log.append((t, ni, role,
                             _parse_ip_list(tm.group(3)),
                             _parse_ip_list(tm.group(4)),
                             _parse_ip_list(tm.group(5))))
            raw_events.append((t, nd, msg))
            continue

        # BCAST_RECV line
        bm = BCAST_RE.search(msg)
        if bm:
            ptype    = bm.group(1)
            from_idx = _ip_to_idx(bm.group(2))
            recv_idx = _ip_to_idx(bm.group(3))
            rreq_id  = int(bm.group(4)) if bm.group(4) else 0
            if 0 <= from_idx < N and 0 <= recv_idx < N:
                bcast_log.append((t, ptype, from_idx, recv_idx, rreq_id))
            raw_events.append((t, nd, msg))
            continue

        raw_events.append((t, nd, msg))

if not raw_events and not pos_log:
    print("ERROR: Khong tim thay su kien nao trong log.")
    sys.exit(1)

T_MAX = max(
    raw_events[-1][0] if raw_events else 0.0,
    max((v[-1][0] for v in pos_log.values()), default=0.0)
)
print(f"Parsed {len(raw_events)} protocol events | "
      f"POS: {sum(len(v) for v in pos_log.values())} | "
      f"BCAST_RECV: {len(bcast_log)} | "
      f"TOPO: {len(topo_log)} | "
      f"T_MAX={T_MAX:.2f}s")

HAS_POS = len(pos_log) > 0

# ---------------------------------------------------------------------------
# Position interpolation
# ---------------------------------------------------------------------------
def get_pos(node_idx, t):
    if node_idx not in pos_log or not pos_log[node_idx]:
        cols = math.ceil(math.sqrt(N))
        return (node_idx % cols) * spacing, (node_idx // cols) * spacing
    pts = pos_log[node_idx]
    if t <= pts[0][0]:  return pts[0][1], pts[0][2]
    if t >= pts[-1][0]: return pts[-1][1], pts[-1][2]
    for i in range(len(pts) - 1):
        t0, x0, y0 = pts[i];  t1, x1, y1 = pts[i + 1]
        if t0 <= t <= t1:
            if abs(t1 - t0) < 1e-9: return x0, y0
            a = (t - t0) / (t1 - t0)
            return x0 + a * (x1 - x0), y0 + a * (y1 - y0)
    return pts[-1][1], pts[-1][2]

# ---------------------------------------------------------------------------
# Bounding box
# ---------------------------------------------------------------------------
if HAS_POS:
    if args.areaX > 0 and args.areaY > 0:
        PAD  = args.radio if args.radio > 0 else 10.0
        XLIM = (0 - PAD, args.areaX + PAD)
        YLIM = (0 - PAD, args.areaY + PAD)
    else:
        all_x = [x for pts in pos_log.values() for (_, x, _) in pts if x < 2000]
        all_y = [y for pts in pos_log.values() for (_, _, y) in pts if y < 2000]
        PAD  = 10.0
        XLIM = (min(all_x) - PAD, max(all_x) + PAD) if all_x else (0, 200)
        YLIM = (min(all_y) - PAD, max(all_y) + PAD) if all_y else (0, 200)
    RADIO_R = args.radio if args.radio > 0 else 50.0
else:
    cols = math.ceil(math.sqrt(N))
    xs   = [(i % cols) * spacing for i in range(N)]
    ys   = [(i // cols) * spacing for i in range(N)]
    PAD  = spacing * 0.8
    XLIM = (min(xs) - PAD, max(xs) + PAD)
    YLIM = (min(ys) - PAD, max(ys) + PAD)
    RADIO_R = args.radio if args.radio > 0 else spacing * 0.8

# ---------------------------------------------------------------------------
# Build protocol state snapshots
# ---------------------------------------------------------------------------
def empty_node():
    return {
        "role":      "unknown",
        "active":    True,
        "routes":    {},
        "goList":    set(),    # IPs (strings)
        "gmMembers": set(),
        "nmSet":     set(),
    }

cur         = {i: empty_node() for i in range(N)}
snapshots   = []
pkt_events  = []   # (t, src_idx, dst_idx, ptype, label)
flush_times = []
last_snap_t = -1.0

def dcopy(s):
    return {i: {
        "role":      s[i]["role"],
        "active":    s[i]["active"],
        "routes":    dict(s[i]["routes"]),
        "goList":    set(s[i]["goList"]),
        "gmMembers": set(s[i]["gmMembers"]),
        "nmSet":     set(s[i]["nmSet"]),
    } for i in range(N)}

for (t, nd, msg) in raw_events:

    # --- System events (nd < 0 or nd >= N) ---
    if nd < 0 or nd >= N:
        if t > last_snap_t + 0.0001:
            snapshots.append((t, dcopy(cur))); last_snap_t = t
        continue

    # --- TOPO update: du lieu chinh xac nhat sau ComputeNM ---
    if "TOPO node=" in msg:
        tm = TOPO_RE.search(msg)
        if tm:
            role_map  = {0: "GO", 1: "GM", 2: "ORPHAN"}
            cur[nd]["role"]      = role_map.get(int(tm.group(2)), "unknown")
            cur[nd]["goList"]    = {a for a in tm.group(3).split(",") if a.strip()}
            cur[nd]["gmMembers"] = {a for a in tm.group(4).split(",") if a.strip()}
            cur[nd]["nmSet"]     = {a for a in tm.group(5).split(",") if a.strip()}

    # --- Protocol state updates ---
    elif "StartClusterSetup" in msg:
        cur[nd]["role"]      = "GO" if "shadowRole=GO" in msg else "GM"
        cur[nd]["goList"]    = set()
        cur[nd]["gmMembers"] = set()
        cur[nd]["nmSet"]     = set()

    elif "OrphanBackoffExpired" in msg:
        cur[nd]["role"] = "GO"

    elif "ORPHAN -> GM" in msg:
        cur[nd]["role"] = "GM"

    elif "HandleOrphan" in msg and "orphan" in msg.lower():
        cur[nd]["role"] = "ORPHAN"

    elif "ComputeNM" in msg and "swapped shadow" in msg:
        m2 = re.search(r"role=(\d+)", msg)
        if m2:
            role_map = {0: "GO", 1: "GM", 2: "ORPHAN"}
            cur[nd]["role"] = role_map.get(int(m2.group(1)), "unknown")

    elif "RecvSetupGo" in msg and "ORPHAN" not in msg and "broadcast" not in msg:
        m2 = re.search(r"GO=(\S+)", msg)
        if m2:
            cur[nd]["goList"].add(m2.group(1))

    elif "RecvSetupGm (GO)" in msg:
        m2 = re.search(r"added ([\d.]+) to shadow\.gmMembers", msg)
        if m2:
            cur[nd]["gmMembers"].add(m2.group(1))

    elif "RecvSetupGm (GM)" in msg and "added" in msg:
        m2 = re.search(r"added ([\d.]+) to shadow\.nmSet", msg)
        if m2:
            cur[nd]["nmSet"].add(m2.group(1))

    elif "route to" in msg and " via " in msg and "RouteOutput" not in msg:
        m2 = re.search(r"route to ([\d.]+) via ([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1)); h = addr_to_idx(m2.group(2))
            if 0 <= d < N and 0 <= h < N:
                cur[nd]["routes"][d] = h

    elif "Hard Flush executed" in msg:
        cur[nd]["routes"]    = {}
        cur[nd]["gmMembers"] = set()
        cur[nd]["nmSet"]     = set()
        cur[nd]["goList"]    = set()
        flush_times.append(t)

    elif "OnMacRetryExceeded" in msg:
        m2 = re.search(r"link to ([\d.]+) failed", msg)
        if m2:
            fh = addr_to_idx(m2.group(1))
            cur[nd]["routes"] = {d: h for d, h in cur[nd]["routes"].items() if h != fh}

    # --- Packet events (unicast) ---
    if "SendRreq" in msg:
        m2 = re.search(r"to ([\d.]+).*rreqId=(\d+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "RREQ", f"#{m2.group(2)}"))

    if "SendRrep" in msg:
        # SendRrep to <upstream> (src=<orig_dst> hops=N)
        m2 = re.search(r"to ([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "RREP", ""))

    if "RouteOutput: route found" in msg:
        m2 = re.search(r"to ([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "DATA", ""))

    if "SendRerr" in msg:
        m2 = re.search(r"dst=([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "RERR", ""))

    if t > last_snap_t + 0.0001:
        snapshots.append((t, dcopy(cur))); last_snap_t = t

if not snapshots:
    snapshots.append((0.0, dcopy(cur)))

frame_times = list(np.arange(0.0, T_MAX + args.step, args.step))
N_FRAMES    = len(frame_times)
print(f"Snapshots={len(snapshots)} | PktEvents={len(pkt_events)} | "
      f"Frames={N_FRAMES} | HasPOS={HAS_POS}")

# ---------------------------------------------------------------------------
# PDR
# ---------------------------------------------------------------------------
data_sent_times = [pt for (pt, s, d, tp, _) in pkt_events
                   if tp in ("RREQ", "DATA") and s == SRC_IDX and d == DST_IDX]
data_recv_times = [pt for (pt, s, d, tp, _) in pkt_events
                   if tp == "RREP" and s == DST_IDX and d == SRC_IDX]

# ---------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------
def get_snap_at(t):
    snap = snapshots[0][1]
    for (st, s) in snapshots:
        if st <= t: snap = s
        else:       break
    return snap

def get_unicast_pkts_near(t, window=None):
    """Tra ve cac unicast packet events trong cua so [t-w, t]."""
    w = window if window is not None else args.step * 3
    return [(pt, s, d, tp, lb) for (pt, s, d, tp, lb) in pkt_events
            if t - w <= pt <= t]

def get_bcast_near(t, window=None):
    """Tra ve cac broadcast recv events trong cua so [t-w, t].
    Returns list of (pt, ptype, from_idx, recv_idx, rreq_id)"""
    w = window if window is not None else BCAST_WIN
    return [(pt, pt2, fi, ri, rid) for (pt, pt2, fi, ri, rid) in bcast_log
            if t - w <= pt <= t]

def get_topo_at(t):
    """Lay topology (dict node_idx -> {role,goList,gmMembers,nmSet}) tai thoi diem t.
    Dua tren TOPO log — chinh xac hon snapshot vi TOPO chi emit sau ComputeNM."""
    topo = {}
    for (tt, ni, role, goList, gmMembers, nmSet) in topo_log:
        if tt <= t:
            topo[ni] = {"role": role, "goList": goList,
                        "gmMembers": gmMembers, "nmSet": nmSet}
        else:
            break
    return topo

# ---------------------------------------------------------------------------
# Visual config
# ---------------------------------------------------------------------------
ROLE_COLOR = {"GO": "#2ecc71", "GM": "#3498db",
              "ORPHAN": "#e67e22", "unknown": "#7f8c8d"}
INACTIVE_C = "#c0392b"

PTYPE_COLOR = {
    "RREQ":     "#f0a500",
    "RREP":     "#b57bee",
    "DATA":     "#3fb950",
    "RERR":     "#f85149",
    "SETUP_GO": "#00d4ff",
    "SETUP_GM": "#ff80ab",
}
PTYPE_LS = {
    "RREQ": "-", "RREP": "-", "DATA": "-",
    "RERR": "--", "SETUP_GO": "-.", "SETUP_GM": "-.",
}

# Link colors
LINK_GO_GM = "#2ecc71"   # GO-GM: xanh la
LINK_GM_NM = "#f0a500"   # GM-NM: cam
LINK_GO_GO = "#00d4ff"   # GO-GO (NO list): xanh duong nhat

TRAIL_C  = "#8b949e"
BG_OUTER = "#0d1117"
BG_INNER = "#161b22"

LEGEND_H = [
    mpatches.Patch(color=ROLE_COLOR["GO"],     label="GO  (Group Owner)"),
    mpatches.Patch(color=ROLE_COLOR["GM"],     label="GM  (Group Member)"),
    mpatches.Patch(color=ROLE_COLOR["ORPHAN"], label="ORPHAN"),
    Line2D([0],[0], color=LINK_GO_GM, lw=2.0, alpha=0.7,       label="GO↔GM link"),
    Line2D([0],[0], color=LINK_GM_NM, lw=1.5, alpha=0.6, ls="--", label="GM↔NM border"),
    Line2D([0],[0], color=LINK_GO_GO, lw=1.5, alpha=0.5, ls=":", label="GO↔GO (NO)"),
    Line2D([0],[0], color=PTYPE_COLOR["SETUP_GO"], lw=1.5, ls="-.", label="SETUP_GO bcast"),
    Line2D([0],[0], color=PTYPE_COLOR["SETUP_GM"], lw=1.5, ls="-.", label="SETUP_GM bcast"),
    Line2D([0],[0], color=PTYPE_COLOR["RREQ"], lw=2,            label="RREQ bcast"),
    Line2D([0],[0], color=PTYPE_COLOR["RREP"], lw=2,            label="RREP unicast"),
    Line2D([0],[0], color=PTYPE_COLOR["DATA"], lw=2,            label="DATA"),
    Line2D([0],[0], color=PTYPE_COLOR["RERR"], lw=2, ls="--",   label="RERR"),
    Line2D([0],[0], color=TRAIL_C,             lw=1.0, alpha=0.4, label="Movement trail"),
    Line2D([0],[0], color="#f85149",           lw=1.5,          label="Hard Flush"),
]

# ---------------------------------------------------------------------------
# Figure layout
# ---------------------------------------------------------------------------
fig = plt.figure(figsize=(16, 9), facecolor=BG_OUTER)
try:
    fig.canvas.manager.set_window_title("DPCR Visualizer v2")
except Exception:
    pass

gs = gridspec.GridSpec(
    3, 2,
    figure=fig,
    width_ratios=[3, 1],
    height_ratios=[10, 1, 1],
    hspace=0.06, wspace=0.07,
    left=0.04, right=0.97,
    top=0.95, bottom=0.13,
)
ax_main = fig.add_subplot(gs[0, 0])
ax_info = fig.add_subplot(gs[0, 1])
ax_tl   = fig.add_subplot(gs[1, :])
ax_ctrl = fig.add_subplot(gs[2, :])
ax_ctrl.axis("off"); ax_ctrl.set_facecolor(BG_OUTER)

# Sliders
ax_sl_time = fig.add_axes([0.04, 0.075, 0.70, 0.022], facecolor="#21262d")
sl_time = Slider(ax_sl_time, "t (s)", 0.0, max(T_MAX, 0.01),
                 valinit=0.0, valstep=args.step, color="#f0a500")
sl_time.label.set_color("#c9d1d9"); sl_time.valtext.set_color("#f0a500")

ax_sl_spd = fig.add_axes([0.78, 0.075, 0.18, 0.022], facecolor="#21262d")
sl_spd = Slider(ax_sl_spd, "Speed", 0.1, 20.0,
                valinit=args.speed, valstep=0.1, color="#3fb950")
sl_spd.label.set_color("#c9d1d9"); sl_spd.valtext.set_color("#3fb950")

# Buttons
BTN_Y = 0.035; BTN_H = 0.04
bax = {
    "first": fig.add_axes([0.04,  BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
    "prev":  fig.add_axes([0.09,  BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
    "play":  fig.add_axes([0.145, BTN_Y, 0.07, BTN_H], facecolor="#21262d"),
    "next":  fig.add_axes([0.22,  BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
    "last":  fig.add_axes([0.265, BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
}
btn_first = Button(bax["first"], "|◀",      color="#21262d", hovercolor="#30363d")
btn_prev  = Button(bax["prev"],  "◀◀",      color="#21262d", hovercolor="#30363d")
btn_play  = Button(bax["play"],  "⏸ Pause", color="#21262d", hovercolor="#30363d")
btn_next  = Button(bax["next"],  "▶▶",      color="#21262d", hovercolor="#30363d")
btn_last  = Button(bax["last"],  "▶|",      color="#21262d", hovercolor="#30363d")
for b in [btn_first, btn_prev, btn_play, btn_next, btn_last]:
    b.label.set_color("#c9d1d9"); b.label.set_fontsize(9)

state = {"fi": 0, "playing": True, "speed": args.speed, "last_wall": 0.0}

# ---------------------------------------------------------------------------
# Draw helpers
# ---------------------------------------------------------------------------
def _draw_arrow(ax, x0, y0, x1, y1, color, alpha, lw=1.8, ls="-",
                arrowstyle="->", mutation_scale=12, zorder=5):
    """Ve mui ten tu (x0,y0) den (x1,y1)."""
    ax.annotate("",
        xy=(x1, y1), xytext=(x0, y0),
        arrowprops=dict(arrowstyle=arrowstyle, color=color, lw=lw,
                        alpha=alpha, linestyle=ls,
                        mutation_scale=mutation_scale),
        zorder=zorder)

def _draw_link(ax, x0, y0, x1, y1, color, alpha, lw, ls="-", zorder=2):
    ax.plot([x0, x1], [y0, y1], ls, color=color, alpha=alpha, lw=lw, zorder=zorder)

# ---------------------------------------------------------------------------
# Main draw
# ---------------------------------------------------------------------------
def draw_main(fi):
    t       = frame_times[fi]
    snap    = get_snap_at(t)
    topo    = get_topo_at(t)
    cur_pos = {i: get_pos(i, t) for i in range(N)}
    unicast = get_unicast_pkts_near(t)
    bcast   = get_bcast_near(t)

    ax_main.cla()
    ax_main.set_facecolor(BG_INNER)
    ax_main.set_xlim(*XLIM); ax_main.set_ylim(*YLIM)
    ax_main.set_aspect("equal")
    ax_main.tick_params(colors="#8b949e", labelsize=7)
    for sp in ax_main.spines.values(): sp.set_edgecolor("#30363d")
    ax_main.set_xlabel("X (m)", color="#8b949e", fontsize=8)
    ax_main.set_ylabel("Y (m)", color="#8b949e", fontsize=8)

    # Hard flush flash
    if any(abs(t - ft) < args.step for ft in flush_times):
        ax_main.set_facecolor("#1a0a0a")
        ax_main.text(0.5, 0.97, "⚡ HARD FLUSH",
                     transform=ax_main.transAxes, ha="center",
                     fontsize=11, color="#f85149", fontweight="bold", va="top",
                     bbox=dict(boxstyle="round,pad=0.3", facecolor="#2d0a0a",
                               alpha=0.9, edgecolor="#f85149"))

    # --- Movement trails ---
    if HAS_POS and args.trail > 0:
        for i in range(N):
            if not snap[i]["active"]: continue
            tpts = []
            for k in range(args.trail, 0, -1):
                px, py = get_pos(i, max(0.0, t - k * args.step))
                if px < 5000: tpts.append((px, py))
            cx, cy = get_pos(i, t)
            if cx < 5000: tpts.append((cx, cy))
            if len(tpts) >= 2:
                for k in range(len(tpts) - 1):
                    a = 0.05 + 0.35 * (k / max(1, len(tpts) - 1))
                    ax_main.plot([tpts[k][0], tpts[k+1][0]],
                                 [tpts[k][1], tpts[k+1][1]],
                                 "-", color=TRAIL_C, alpha=a, lw=1.0, zorder=1)

    # --- Radio circles ---
    for i in range(N):
        if snap[i]["active"]:
            x, y = cur_pos[i]
            if x < 5000:
                ax_main.add_patch(plt.Circle((x, y), RADIO_R,
                    color="#ffffff", alpha=0.018, fill=True, zorder=0))
                ax_main.add_patch(plt.Circle((x, y), RADIO_R,
                    color="#ffffff", alpha=0.06, fill=False, lw=0.5, zorder=0))

    # ====================================================================
    # CLUSTER TOPOLOGY LINKS — dua tren TOPO log (chinh xac nhat)
    # Neu chua co TOPO, fallback ve snapshot state
    # ====================================================================
    drawn_links = set()

    def draw_topology_links(state_src, idx):
        """Ve cac link cluster tu state_src (dict co goList/gmMembers/nmSet)."""
        xi, yi = cur_pos[idx]
        if xi >= 5000: return

        # GO -> GM links (tu gmMembers cua GO)
        if state_src.get("role") in ("GO", 0):
            for gm_ip in state_src.get("gmMembers", set()):
                gm_idx = addr_to_idx(gm_ip) if isinstance(gm_ip, str) else gm_ip
                if 0 <= gm_idx < N and snap[gm_idx]["active"]:
                    key = (min(idx, gm_idx), max(idx, gm_idx), "go_gm")
                    if key not in drawn_links:
                        xg, yg = cur_pos[gm_idx]
                        if xg < 5000:
                            _draw_link(ax_main, xi, yi, xg, yg,
                                       LINK_GO_GM, 0.55, 1.8, "-", zorder=2)
                        drawn_links.add(key)

        # GM -> GO links (tu goList cua GM)
        for go_ip in state_src.get("goList", set()):
            go_idx = addr_to_idx(go_ip) if isinstance(go_ip, str) else go_ip
            if 0 <= go_idx < N and snap[go_idx]["active"]:
                role_go = topo.get(go_idx, {}).get("role", snap[go_idx]["role"])
                # Kiem tra go_idx co phai GO khong
                is_go = (role_go in (0, "GO"))
                if is_go:
                    key = (min(idx, go_idx), max(idx, go_idx), "go_gm")
                else:
                    key = (min(idx, go_idx), max(idx, go_idx), "go_go")
                if key not in drawn_links:
                    xg, yg = cur_pos[go_idx]
                    if xg < 5000:
                        if is_go:
                            _draw_link(ax_main, xi, yi, xg, yg,
                                       LINK_GO_GM, 0.55, 1.8, "-", zorder=2)
                        else:
                            _draw_link(ax_main, xi, yi, xg, yg,
                                       LINK_GO_GO, 0.4, 1.2, ":", zorder=2)
                    drawn_links.add(key)

        # GM -> NM links
        for nm_ip in state_src.get("nmSet", set()):
            nm_idx = addr_to_idx(nm_ip) if isinstance(nm_ip, str) else nm_ip
            if 0 <= nm_idx < N and snap[nm_idx]["active"]:
                key = (min(idx, nm_idx), max(idx, nm_idx), "nm")
                if key not in drawn_links:
                    xn, yn = cur_pos[nm_idx]
                    if xn < 5000:
                        _draw_link(ax_main, xi, yi, xn, yn,
                                   LINK_GM_NM, 0.5, 1.4, "--", zorder=2)
                    drawn_links.add(key)

    # Uu tien TOPO log (chinh xac nhat — tu ComputeNM)
    for i in range(N):
        if not snap[i]["active"]: continue
        if i in topo:
            draw_topology_links(topo[i], i)
        else:
            # Fallback: dung snapshot state (shadow-based, co the chua swap)
            draw_topology_links(snap[i], i)

    # ====================================================================
    # BROADCAST ARROWS — SETUP_GO, SETUP_GM, RREQ den tung node receiver
    # ====================================================================
    bcast_drawn = set()
    for (pt, ptype, from_idx, recv_idx, rreq_id) in bcast:
        if from_idx == recv_idx: continue
        if not snap[from_idx]["active"]: continue
        x0, y0 = cur_pos[from_idx]
        x1, y1 = cur_pos[recv_idx]
        if x0 >= 5000 or x1 >= 5000: continue

        age   = max(0.0, t - pt)
        alpha = max(0.08, 0.7 - age / BCAST_WIN * 0.6)
        color = PTYPE_COLOR.get(ptype, "#8b949e")
        ls    = PTYPE_LS.get(ptype, "-.")

        key = (from_idx, recv_idx, ptype, int(pt * 100))
        if key not in bcast_drawn:
            _draw_arrow(ax_main, x0, y0, x1, y1, color, alpha,
                        lw=1.4, ls=ls, mutation_scale=10, zorder=4)
            # Nhan nho o giua duong
            mx, my = (x0 + x1) / 2, (y0 + y1) / 2
            lbl = ptype
            if ptype == "RREQ" and rreq_id:
                lbl = f"RREQ#{rreq_id}"
            ax_main.text(mx, my, lbl, fontsize=4.5, color=color, alpha=alpha,
                         ha="center", va="center", zorder=5,
                         bbox=dict(boxstyle="round,pad=0.08",
                                   facecolor=BG_INNER, alpha=0.45, edgecolor="none"))
            bcast_drawn.add(key)

    # ====================================================================
    # UNICAST ARROWS — RREP, DATA, RERR
    # ====================================================================
    for (pt, src, dst, ptype, lbl) in unicast:
        if ptype in ("RREQ",): continue  # RREQ da ve qua bcast
        if not (0 <= src < N and 0 <= dst < N): continue
        if not snap[src]["active"]: continue
        x0, y0 = cur_pos[src]; x1, y1 = cur_pos[dst]
        if x0 >= 5000 or x1 >= 5000: continue
        age   = max(0.0, t - pt)
        alpha = max(0.12, 1.0 - age / (args.step * 3))
        color = PTYPE_COLOR.get(ptype, "#8b949e")
        ls    = PTYPE_LS.get(ptype, "-")
        _draw_arrow(ax_main, x0, y0, x1, y1, color, alpha,
                    lw=2.2, ls=ls, mutation_scale=14, zorder=5)
        mx, my = (x0 + x1) / 2, (y0 + y1) / 2
        ax_main.text(mx, my, ptype, fontsize=5, color=color, alpha=alpha,
                     ha="center", va="center", zorder=6,
                     bbox=dict(boxstyle="round,pad=0.1",
                               facecolor=BG_INNER, alpha=0.5, edgecolor="none"))

    # ====================================================================
    # NODES
    # ====================================================================
    for i in range(N):
        x, y = cur_pos[i]
        st   = snap[i]

        if x >= 5000 or not st["active"]:
            last_valid = None
            if i in pos_log:
                for (pt2, px, py) in reversed(pos_log[i]):
                    if pt2 <= t and px < 5000:
                        last_valid = (px, py); break
            if last_valid:
                ax_main.plot(*last_valid, "x", ms=14, color=INACTIVE_C,
                             markeredgewidth=2.5, zorder=4)
                ax_main.text(last_valid[0], last_valid[1] + RADIO_R * 0.08,
                             f"n{i}\nOUT", ha="center", va="bottom",
                             fontsize=5.5, color=INACTIVE_C, zorder=5)
            continue

        role  = st["role"]
        color = ROLE_COLOR.get(role, ROLE_COLOR["unknown"])

        # Glow khi co packet event
        if any(s == i or d == i for (_, s, d, _, _) in unicast):
            ax_main.add_patch(plt.Circle((x, y), RADIO_R * 0.10,
                color=color, alpha=0.3, zorder=3))
        if any(fi2 == i or ri == i for (_, _, fi2, ri, _) in bcast):
            ax_main.add_patch(plt.Circle((x, y), RADIO_R * 0.08,
                color="#ffffff", alpha=0.12, zorder=3))

        # Node shape
        if role == "GO":
            ax_main.plot(x, y, "*", ms=18, color=color,
                         markeredgecolor="white", markeredgewidth=0.8, zorder=4)
        elif role == "ORPHAN":
            ax_main.plot(x, y, "D", ms=12, color=color,
                         markeredgecolor="white", markeredgewidth=0.8, zorder=4)
        else:
            ax_main.plot(x, y, "o", ms=13, color=color,
                         markeredgecolor="white", markeredgewidth=0.7, zorder=4)

        # Velocity arrow
        if HAS_POS and i in pos_log and len(pos_log[i]) >= 2:
            dt = args.step
            xp, yp = get_pos(i, max(0, t - dt))
            vx, vy = (x - xp) / dt, (y - yp) / dt
            spd = math.hypot(vx, vy)
            if spd > 0.5:
                sc = min(RADIO_R * 0.5, spd * 0.6)
                ax_main.annotate("",
                    xy=(x + vx / spd * sc, y + vy / spd * sc),
                    xytext=(x, y),
                    arrowprops=dict(arrowstyle="-|>", color=color,
                                    lw=1.0, alpha=0.45, mutation_scale=7),
                    zorder=3)

        # Label
        role_lbl = f"\n{role}" if role in ("GO", "ORPHAN") else ""
        rt_n     = len(st["routes"])
        rt_lbl   = f"\n[{rt_n}rt]" if rt_n > 0 else ""
        off      = RADIO_R * 0.14
        ax_main.text(x, y + off, f"n{i}{role_lbl}{rt_lbl}",
                     ha="center", va="bottom", fontsize=6,
                     color="white", zorder=5, linespacing=1.3)

    # SRC / DST highlight
    for idx2, lbl2, ec in [(SRC_IDX, "SRC", "#f0a500"), (DST_IDX, "DST", "#f85149")]:
        sx2, sy2 = cur_pos[idx2]
        if sx2 < 5000:
            ax_main.plot(sx2, sy2, "s", ms=24, color="none",
                         markeredgecolor=ec, markeredgewidth=2.5, zorder=6)
            ax_main.text(sx2, sy2 - RADIO_R * 0.22, lbl2,
                         ha="center", fontsize=8, color=ec,
                         fontweight="bold", zorder=6)

    # Legend
    ax_main.legend(handles=LEGEND_H, loc="upper left", fontsize=5.5,
                   facecolor="#161b22", edgecolor="#30363d",
                   labelcolor="white", framealpha=0.9, ncol=2)

    # Stats bar
    n_go  = sum(1 for i in range(N) if snap[i]["role"] == "GO"  and snap[i]["active"])
    n_gm  = sum(1 for i in range(N) if snap[i]["role"] == "GM"  and snap[i]["active"])
    n_orp = sum(1 for i in range(N) if snap[i]["role"] == "ORPHAN" and snap[i]["active"])
    n_rt  = sum(len(snap[i]["routes"]) for i in range(N))
    n_lk  = len(drawn_links)
    ax_main.text(0.01, 0.01,
                 f"GO={n_go}  GM={n_gm}  ORPHAN={n_orp}  "
                 f"RouteEntries={n_rt}  Links={n_lk}",
                 transform=ax_main.transAxes, fontsize=7.5,
                 color="#c9d1d9", va="bottom",
                 bbox=dict(boxstyle="round,pad=0.4", facecolor="#161b22",
                           alpha=0.88, edgecolor="#30363d"))

    play_str = "▶ PLAY" if state["playing"] else "⏸ PAUSE"
    mob_str  = "waypoint" if HAS_POS else "grid"
    ax_main.set_title(
        f"DPCR  t={t:.2f}s/{T_MAX:.1f}s  |  "
        f"n={N}  {mob_str}  [{play_str}  {state['speed']:.1f}x]",
        color="#c9d1d9", fontsize=10, pad=5, loc="left")


# ---------------------------------------------------------------------------
# Info panel
# ---------------------------------------------------------------------------
def draw_info(fi):
    t    = frame_times[fi]
    snap = get_snap_at(t)
    topo = get_topo_at(t)

    ax_info.cla()
    ax_info.set_facecolor(BG_INNER)
    ax_info.set_xlim(0, 1); ax_info.set_ylim(0, 1)
    ax_info.axis("off")

    y = 0.98

    def txt(s, color="#c9d1d9", fs=7.0, bold=False):
        nonlocal y
        w = "bold" if bold else "normal"
        ax_info.text(0.04, y, s, color=color, fontsize=fs, va="top",
                     fontweight=w, fontfamily="monospace")
        y -= 0.033

    def sep():
        nonlocal y
        ax_info.axhline(y + 0.015, color="#30363d", lw=0.6, xmin=0.02, xmax=0.98)
        y -= 0.008

    # PDR
    n_sent = sum(1 for pt in data_sent_times if pt <= t)
    n_recv = sum(1 for pt in data_recv_times if pt <= t)
    pdr    = (n_recv / n_sent * 100) if n_sent > 0 else 0.0
    pc     = "#3fb950" if pdr >= 50 else ("#f0a500" if pdr >= 25 else "#f85149")
    txt(f"PDR  n{SRC_IDX}→n{DST_IDX}", "#8b949e", 7, True)
    txt(f"Sent={n_sent}  Recv={n_recv}  PDR={pdr:.0f}%", pc, 8, True)
    sep()

    # Cluster summary
    txt("Cluster topology", "#8b949e", 7, True)
    for i in range(N):
        if not snap[i]["active"]: continue
        st   = topo.get(i, snap[i])
        role = st.get("role", "?")
        if isinstance(role, int):
            role = {0: "GO", 1: "GM", 2: "ORPHAN"}.get(role, "?")
        gm_n  = len(st.get("gmMembers", set()))
        nm_n  = len(st.get("nmSet", set()))
        go_n  = len(st.get("goList", set()))
        rc    = ROLE_COLOR.get(role, "#7f8c8d")
        parts = [f"n{i}:{role}"]
        if gm_n: parts.append(f"gm={gm_n}")
        if go_n: parts.append(f"go={go_n}")
        if nm_n: parts.append(f"nm={nm_n}")
        rt_n = len(snap[i]["routes"])
        if rt_n: parts.append(f"rt={rt_n}")
        txt("  " + "  ".join(parts), rc, 5.8)
        if y < 0.35: break
    sep()

    # Recent events
    txt("Recent events", "#8b949e", 7, True)
    all_ev = sorted(
        [(pt, s, d, tp, lb) for (pt, s, d, tp, lb) in pkt_events if pt <= t],
        key=lambda x: x[0], reverse=True)
    for (pt, src, dst, tp, lb) in all_ev[:12]:
        c   = PTYPE_COLOR.get(tp, "#8b949e")
        row = f"+{pt:6.1f}  n{src}→n{dst}  {tp}"
        if lb: row += f" {lb}"
        txt(row, c, 5.5)
        if y < 0.04: break

    # Broadcast recv count in window
    if bcast_log:
        sep()
        bw = get_bcast_near(t)
        counts: dict = defaultdict(int)
        for (_, pt2, fi2, ri, _) in bw:
            counts[pt2] += 1
        total_bcast = sum(counts.values())
        txt(f"Bcast recvs in win: {total_bcast}", "#79c0ff", 6)


# ---------------------------------------------------------------------------
# Timeline
# ---------------------------------------------------------------------------
def draw_timeline(fi):
    t = frame_times[fi]
    ax_tl.cla()
    ax_tl.set_facecolor(BG_INNER)
    ax_tl.set_xlim(0, T_MAX); ax_tl.set_ylim(0, 1)
    ax_tl.set_yticks([])
    ax_tl.tick_params(colors="#8b949e", labelsize=7)
    for sp in ax_tl.spines.values(): sp.set_edgecolor("#30363d")
    ax_tl.set_xlabel("Time (s)", color="#8b949e", fontsize=7, labelpad=1)

    ax_tl.axhspan(0, 1, color="#21262d", alpha=0.5)

    # Flush markers
    for ft in set(flush_times):
        ax_tl.axvline(ft, color="#f85149", alpha=0.7, lw=1.5, zorder=3)

    # Packet tick marks by type
    for (pt, src, dst, tp, lb) in pkt_events:
        c = PTYPE_COLOR.get(tp, "#8b949e")
        ax_tl.plot(pt, 0.5, "|", color=c, alpha=0.35, ms=7, zorder=2)

    # Broadcast events
    for (pt, ptype, fi2, ri, _) in bcast_log:
        c = PTYPE_COLOR.get(ptype, "#8b949e")
        ax_tl.plot(pt, 0.2, "|", color=c, alpha=0.2, ms=5, zorder=2)

    # Current time indicator
    ax_tl.axvspan(0, t, alpha=0.1, color="#f0a500", zorder=1)
    ax_tl.axvline(t, color="#f0a500", lw=2.5, zorder=5)
    ax_tl.text(min(t + T_MAX * 0.005, T_MAX * 0.97), 0.82,
               f"{t:.2f}s", ha="left", va="top", fontsize=6.5,
               color="#f0a500", zorder=6)
    if flush_times:
        ax_tl.text(0.002, 0.15, "▼ Flush",
                   transform=ax_tl.transAxes, fontsize=5.5,
                   color="#f85149", va="bottom")


def redraw(fi):
    draw_main(fi)
    draw_info(fi)
    draw_timeline(fi)
    sl_time.eventson = False
    sl_time.set_val(frame_times[fi])
    sl_time.eventson = True
    fig.canvas.draw_idle()

redraw(0)

# ---------------------------------------------------------------------------
# Callbacks
# ---------------------------------------------------------------------------
def on_time_slider(val):
    fi = max(0, min(N_FRAMES - 1, int(round(val / args.step))))
    state["fi"] = fi; redraw(fi)

def on_speed_slider(val):
    state["speed"] = val

def on_play(event):
    state["playing"] = not state["playing"]
    btn_play.label.set_text("⏸ Pause" if state["playing"] else "▶ Play")
    fig.canvas.draw_idle()

def on_prev(event):
    state["playing"] = False; btn_play.label.set_text("▶ Play")
    fi = max(0, state["fi"] - 1); state["fi"] = fi; redraw(fi)

def on_next(event):
    state["playing"] = False; btn_play.label.set_text("▶ Play")
    fi = min(N_FRAMES - 1, state["fi"] + 1); state["fi"] = fi; redraw(fi)

def on_first(event):
    state["playing"] = False; btn_play.label.set_text("▶ Play")
    state["fi"] = 0; redraw(0)

def on_last(event):
    state["playing"] = False; btn_play.label.set_text("▶ Play")
    state["fi"] = N_FRAMES - 1; redraw(N_FRAMES - 1)

def on_key(event):
    k = event.key
    if   k == " ":     on_play(None)
    elif k == "right": on_next(None)
    elif k == "left":  on_prev(None)
    elif k == "home":  on_first(None)
    elif k == "end":   on_last(None)

sl_time.on_changed(on_time_slider)
sl_spd.on_changed(on_speed_slider)
btn_play.on_clicked(on_play)
btn_prev.on_clicked(on_prev)
btn_next.on_clicked(on_next)
btn_first.on_clicked(on_first)
btn_last.on_clicked(on_last)
fig.canvas.mpl_connect("key_press_event", on_key)

# ---------------------------------------------------------------------------
# Animation loop
# ---------------------------------------------------------------------------
def tick(_):
    if not state["playing"]: return
    now = time.monotonic()
    spd = max(0.1, state["speed"])
    if now - state["last_wall"] < args.step / spd: return
    state["last_wall"] = now
    state["fi"] = (state["fi"] + 1) % N_FRAMES
    redraw(state["fi"])

ani = anim_mod.FuncAnimation(
    fig, tick, interval=50, cache_frame_data=False, blit=False)

print()
print("Controls:")
print("  Space / Play button  — Play / Pause")
print("  ← → arrow keys       — lui / tien 1 frame")
print("  Home / End           — ve dau / cuoi")
print("  Slider trai          — keo toi bat ky thoi diem")
print("  Slider phai (Speed)  — thay doi toc do (0.1x – 20x)")
print("  Dong cua so          — thoat")
print()

plt.show()
