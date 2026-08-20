"""
DPCR Interactive Network Visualizer (with node movement)
=========================================================
Cach dung:
  cd /home/nguyenngocuoc/ns3-workspace/ns-allinone-3.41/ns-3.41

  # Buoc 1: chay simulation va luu log
  NS_LOG="DpcrProtocol=info|prefix_time|prefix_node" \\
    ./ns3 run "scratch/DPCR/dpcr --time=120" \\
    2> dpcr-trace.log

  # Buoc 2: mo visualizer (chay tu thu muc scratch/)
  python3 DPCR/visualize/visualize.py ../dpcr-trace.log \\
    --size 10 --areaX 7 --areaY 12 --radio 4 \\
    --src 0 --dst 9 --step 0.5 --speed 3

Tham so chinh:
  --size    So node (phai khop voi sim)
  --areaX   Chieu ngang khu vuc (m)
  --areaY   Chieu doc khu vuc (m)
  --radio   Ban kinh phu song (m)
  --src     Index SRC node (mac dinh: 0)
  --dst     Index DST node (mac dinh: size-1)
  --step    Time step moi frame (s), nen = 0.5
  --speed   Toc do phat ban dau (frame/s)
  --trail   So frame hien thi duong di

Dieu khien:
  Space / Play/Pause  -- dung / tiep tuc
  Slider trai         -- keo toi bat ky thoi diem
  ◀◀ / ▶▶             -- lui / tien 1 frame
  |◀ / ▶|             -- ve dau / cuoi
  Slider Speed        -- thay doi toc do (0.1x - 20x)
  Dong cua so         -- thoat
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

# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------
parser = argparse.ArgumentParser(description="DPCR Interactive Visualizer")
parser.add_argument("logfile",               help="NS3 log file (stderr)")
parser.add_argument("--size",    type=int,   default=10)
parser.add_argument("--spacing", type=float, default=25.0,
                    help="Grid spacing (m) — chi dung khi khong co POS log")
parser.add_argument("--step",    type=float, default=0.5,
                    help="Time step moi frame (s)")
parser.add_argument("--speed",   type=float, default=2.0,
                    help="Toc do phat ban dau (frame/s sim)")
parser.add_argument("--radio",   type=float, default=0.0,
                    help="Ban kinh radio range (m), 0=tu tinh")
parser.add_argument("--trail",   type=int,   default=8,
                    help="So frame hien thi duong di (trail)")
parser.add_argument("--areaX",   type=float, default=0.0,
                    help="Chieu ngang khu vuc (m), 0=tu tinh tu POS log")
parser.add_argument("--areaY",   type=float, default=0.0,
                    help="Chieu doc khu vuc (m), 0=tu tinh tu POS log")
parser.add_argument("--src",     type=int,   default=0,
                    help="Index cua SRC node (mac dinh: 0)")
parser.add_argument("--dst",     type=int,   default=-1,
                    help="Index cua DST node (mac dinh: size-1)")
args = parser.parse_args()

N        = args.size
spacing  = args.spacing

# SRC va DST node index
SRC_IDX = args.src
DST_IDX = args.dst if args.dst >= 0 else (N - 1)

# ---------------------------------------------------------------------------
# Parse log
# ---------------------------------------------------------------------------
LINE_RE = re.compile(r"^\+(\d+\.\d+)s\s+(-?\d+)\s+(.+)$")
POS_RE  = re.compile(r"POS node=(\d+) x=([\d.\-]+) y=([\d.\-]+)")

raw_events = []
pos_log    = {}   # node_idx -> [(time, x, y), ...]

with open(args.logfile) as f:
    for line in f:
        m = LINE_RE.match(line.strip())
        if not m:
            continue
        t   = float(m.group(1))
        nd  = int(m.group(2))
        msg = m.group(3)

        # Parse POS line
        pm = POS_RE.search(msg)
        if pm:
            ni = int(pm.group(1))
            px = float(pm.group(2))
            py = float(pm.group(3))
            if ni not in pos_log:
                pos_log[ni] = []
            pos_log[ni].append((t, px, py))
        else:
            raw_events.append((t, nd, msg))

if not raw_events and not pos_log:
    print("ERROR: Khong tim thay su kien nao.")
    sys.exit(1)

T_MAX = max(
    raw_events[-1][0] if raw_events else 0.0,
    max((v[-1][0] for v in pos_log.values()), default=0.0)
)
print(f"Parsed {len(raw_events)} protocol events  "
      f"|  POS records: {sum(len(v) for v in pos_log.values())}  "
      f"|  T_MAX={T_MAX:.2f}s")

HAS_POS = len(pos_log) > 0

# ---------------------------------------------------------------------------
# Position interpolation
# ---------------------------------------------------------------------------
def get_pos(node_idx, t):
    """
    Tra ve (x, y) tai thoi diem t bang linear interpolation.
    Neu khong co POS log, dung grid tinh.
    """
    if node_idx not in pos_log or len(pos_log[node_idx]) == 0:
        # fallback: grid layout
        cols = math.ceil(math.sqrt(N))
        return (node_idx % cols) * spacing, (node_idx // cols) * spacing

    pts = pos_log[node_idx]  # [(t, x, y), ...]
    if t <= pts[0][0]:
        return pts[0][1], pts[0][2]
    if t >= pts[-1][0]:
        return pts[-1][1], pts[-1][2]

    # tim doan [i, i+1] chua t
    for i in range(len(pts) - 1):
        t0, x0, y0 = pts[i]
        t1, x1, y1 = pts[i + 1]
        if t0 <= t <= t1:
            if abs(t1 - t0) < 1e-9:
                return x0, y0
            alpha = (t - t0) / (t1 - t0)
            return x0 + alpha * (x1 - x0), y0 + alpha * (y1 - y0)

    return pts[-1][1], pts[-1][2]

# ---------------------------------------------------------------------------
# Compute bounding box tu POS log (hoac grid)
# ---------------------------------------------------------------------------
if HAS_POS:
    if args.areaX > 0 and args.areaY > 0:
        # Dung kich thuoc khu vuc co dinh neu truyen vao
        PAD   = args.radio if args.radio > 0 else 1.0
        XLIM  = (0 - PAD, args.areaX + PAD)
        YLIM  = (0 - PAD, args.areaY + PAD)
    else:
        # Tu tinh tu POS log (loc bo gia tri teleport > 2000m)
        all_x = [x for pts in pos_log.values() for (_, x, _) in pts]
        all_y = [y for pts in pos_log.values() for (_, _, y) in pts]
        BOUND = 2000.0
        all_x = [x for x in all_x if x < BOUND]
        all_y = [y for y in all_y if y < BOUND]
        PAD   = 1.0
        XLIM  = (min(all_x) - PAD, max(all_x) + PAD) if all_x else (0, 20)
        YLIM  = (min(all_y) - PAD, max(all_y) + PAD) if all_y else (0, 20)
    RADIO_R = args.radio if args.radio > 0 else 4.0
else:
    cols  = math.ceil(math.sqrt(N))
    PAD   = spacing * 1.2
    xs    = [(i % cols) * spacing for i in range(N)]
    ys    = [(i // cols) * spacing for i in range(N)]
    XLIM  = (min(xs) - PAD, max(xs) + PAD)
    YLIM  = (min(ys) - PAD, max(ys) + PAD)
    RADIO_R = args.radio if args.radio > 0 else spacing * 1.8

# ---------------------------------------------------------------------------
# Build protocol state snapshots
# ---------------------------------------------------------------------------
def addr_to_idx(addr):
    try:
        return int(addr.strip().split(".")[3]) - 1
    except Exception:
        return -1

def empty_node():
    return {"role": "unknown", "active": True,
            "isSilent": False, "routes": {}, "goList": set(),
            "gmMembers": set(), "nmSet": set()}

cur         = {i: empty_node() for i in range(N)}
snapshots   = []
pkt_events  = []
flush_times = []
last_snap_t = -1.0

def dcopy(s):
    return {i: {"role":      s[i]["role"],
                "active":    s[i]["active"],
                "isSilent":  s[i]["isSilent"],
                "routes":    dict(s[i]["routes"]),
                "goList":    set(s[i]["goList"]),
                "gmMembers": set(s[i]["gmMembers"]),
                "nmSet":     set(s[i]["nmSet"])} for i in range(N)}

for (t, nd, msg) in raw_events:
    if nd < 0 or nd >= N:
        if "moved out of coverage" in msg:
            m2 = re.search(r"node-(\d+)", msg)
            if m2:
                mv = int(m2.group(1))
                if 0 <= mv < N:
                    cur[mv]["active"] = False
        if t > last_snap_t + 0.0001:
            snapshots.append((t, dcopy(cur))); last_snap_t = t
        continue

    if "StartClusterSetup" in msg:
        cur[nd]["role"]     = "GO" if "role=GO" in msg else "GM"
        cur[nd]["isSilent"] = False
        cur[nd]["goList"]   = set()
    elif "OrphanBackoffExpired" in msg:
        cur[nd]["role"] = "GO"
    elif "ORPHAN -> GM" in msg:
        cur[nd]["role"] = "GM"
        cur[nd]["isSilent"] = False
    elif "HandleOrphan" in msg and "orphan" in msg.lower():
        cur[nd]["role"] = "ORPHAN"
    elif "ComputeNM" in msg:
        m2 = re.search(r"isSilent=(\w+)", msg)
        if m2:
            cur[nd]["isSilent"] = m2.group(1) in ("1", "true")
    elif "RecvSetupGo" in msg:
        m2 = re.search(r"from ([\d.]+)", msg)
        if m2:
            cur[nd]["goList"].add(m2.group(1))
    elif "RecvSetupGm (GO)" in msg:
        # GO nhan SETUP_GM -> them sender vao gmMembers
        m2 = re.search(r"added ([\d.]+) to gmMembers", msg)
        if m2:
            cur[nd]["gmMembers"].add(m2.group(1))
    elif "RecvSetupGm (GM)" in msg and "added" in msg:
        # GM nhan SETUP_GM tu NM -> them sender vao nmSet
        m2 = re.search(r"added ([\d.]+) to nmSet", msg)
        if m2:
            cur[nd]["nmSet"].add(m2.group(1))
    elif "route to" in msg and " via " in msg and "RouteOutput" not in msg:
        m2 = re.search(r"route to ([\d.]+) via ([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1)); h = addr_to_idx(m2.group(2))
            if 0 <= d < N and 0 <= h < N:
                cur[nd]["routes"][d] = h
    elif "Hard Flush executed" in msg:
        cur[nd]["routes"] = {}; cur[nd]["role"] = "GM"
        cur[nd]["gmMembers"] = set(); cur[nd]["nmSet"] = set()
        cur[nd]["goList"] = set()
        flush_times.append(t)
    elif "moved out of coverage" in msg:
        m2 = re.search(r"node-(\d+)", msg)
        if m2:
            mv = int(m2.group(1))
            if 0 <= mv < N:
                cur[mv]["active"] = False

    if "SendRreq" in msg:
        m2 = re.search(r"to ([\d.]+).*rreqId=(\d+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "RREQ", f"#{m2.group(2)}"))
    elif "SendRrep" in msg:
        m2 = re.search(r"to ([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "RREP", ""))
    elif "RouteOutput: route found" in msg:
        m2 = re.search(r"to ([\d.]+)", msg)
        if m2:
            d = addr_to_idx(m2.group(1))
            if 0 <= d < N:
                pkt_events.append((t, nd, d, "DATA", ""))
    elif "SendRerr" in msg:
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
print(f"Snapshots={len(snapshots)}  PktEvents={len(pkt_events)}  "
      f"Frames={N_FRAMES}  HasPOS={HAS_POS}")

# PDR timeline: dem DATA sent va DATA received theo thoi gian
# data_sent_times: list cac thoi diem gui
# data_recv_times: list cac thoi diem nhan
data_sent_times = [pt for (pt, s, d, tp, _) in pkt_events
                   if tp == "DATA" and s == SRC_IDX and d == DST_IDX]
data_recv_times = [pt for (pt, s, d, tp, _) in pkt_events
                   if tp == "RREP" and d == SRC_IDX and s == DST_IDX]
# fallback: neu khong co DATA/RREP dung tat ca RREQ+RREP tu src/dst
if not data_sent_times:
    data_sent_times = [pt for (pt, s, d, tp, _) in pkt_events
                       if tp == "RREQ" and s == SRC_IDX and d == DST_IDX]

def get_snap_at(t):
    snap = snapshots[0][1]
    for (st, s) in snapshots:
        if st <= t: snap = s
        else:       break
    return snap

def get_pkts_near(t, window=None):
    w = window if window is not None else args.step * 3
    return [(pt, s, d, tp, lb) for (pt, s, d, tp, lb) in pkt_events
            if t - w <= pt <= t]

# ---------------------------------------------------------------------------
# Visual config
# ---------------------------------------------------------------------------
ROLE_COLOR = {"GO": "#2ecc71", "GM": "#3498db",
              "ORPHAN": "#e67e22", "unknown": "#7f8c8d"}
INACTIVE_C  = "#c0392b"
PTYPE_COLOR = {"RREQ": "#f0a500", "RREP": "#b57bee",
               "DATA": "#3fb950", "RERR": "#f85149",
               "DEQUEUE": "#79c0ff"}
PTYPE_LS    = {"RREQ": "-", "RREP": "-", "DATA": "-",
               "RERR": "--", "DEQUEUE": ":"}
ROUTE_C     = "#58a6ff"
TRAIL_C     = "#8b949e"
BG_OUTER    = "#0d1117"
BG_INNER    = "#161b22"

LEGEND_H = [
    mpatches.Patch(color=ROLE_COLOR["GO"],     label="GO  (Group Owner)"),
    mpatches.Patch(color=ROLE_COLOR["GM"],     label="GM  (Group Member)"),
    mpatches.Patch(color=ROLE_COLOR["ORPHAN"], label="ORPHAN"),
    mpatches.Patch(color=INACTIVE_C,           label="Inactive (moved)"),
    Line2D([0],[0], color=PTYPE_COLOR["RREQ"], lw=2,         label="RREQ"),
    Line2D([0],[0], color=PTYPE_COLOR["RREP"], lw=2,         label="RREP"),
    Line2D([0],[0], color=PTYPE_COLOR["DATA"], lw=2,         label="DATA"),
    Line2D([0],[0], color=PTYPE_COLOR["RERR"], lw=2, ls="--",label="RERR"),
    Line2D([0],[0], color="#2ecc71",           lw=1.2, alpha=0.6, label="Cluster link (GO↔GM)"),
    Line2D([0],[0], color="#f0a500",           lw=1.0, alpha=0.6, ls="--", label="NM border link"),
    Line2D([0],[0], color=TRAIL_C,             lw=1.0, alpha=0.4, label="Movement trail"),
    Line2D([0],[0], color="#f85149",           lw=1.5, label="Hard Flush"),
]

# ---------------------------------------------------------------------------
# Figure layout
# ---------------------------------------------------------------------------
fig = plt.figure(figsize=(15, 9), facecolor=BG_OUTER)
fig.canvas.manager.set_window_title("DPCR Interactive Visualizer")

gs = gridspec.GridSpec(
    3, 2,
    figure=fig,
    width_ratios=[3, 1],
    height_ratios=[10, 1, 1],
    hspace=0.06, wspace=0.07,
    left=0.05, right=0.97,
    top=0.95, bottom=0.13,
)
ax_main = fig.add_subplot(gs[0, 0])
ax_info = fig.add_subplot(gs[0, 1])
ax_tl   = fig.add_subplot(gs[1, :])
ax_ctrl = fig.add_subplot(gs[2, :])
ax_ctrl.axis("off")
ax_ctrl.set_facecolor(BG_OUTER)

# Sliders
ax_sl_time = fig.add_axes([0.05, 0.075, 0.70, 0.022], facecolor="#21262d")
sl_time = Slider(ax_sl_time, "t (s)", 0.0, T_MAX,
                 valinit=0.0, valstep=args.step, color="#f0a500")
sl_time.label.set_color("#c9d1d9")
sl_time.valtext.set_color("#f0a500")

ax_sl_spd = fig.add_axes([0.78, 0.075, 0.18, 0.022], facecolor="#21262d")
sl_spd = Slider(ax_sl_spd, "Speed", 0.1, 20.0,
                valinit=args.speed, valstep=0.1, color="#3fb950")
sl_spd.label.set_color("#c9d1d9")
sl_spd.valtext.set_color("#3fb950")

# Buttons
BTN_Y = 0.035; BTN_H = 0.04
bax = {
    "first": fig.add_axes([0.05,  BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
    "prev":  fig.add_axes([0.10,  BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
    "play":  fig.add_axes([0.155, BTN_Y, 0.07, BTN_H], facecolor="#21262d"),
    "next":  fig.add_axes([0.23,  BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
    "last":  fig.add_axes([0.275, BTN_Y, 0.04, BTN_H], facecolor="#21262d"),
}
btn_first = Button(bax["first"], "|◀",       color="#21262d", hovercolor="#30363d")
btn_prev  = Button(bax["prev"],  "◀◀",       color="#21262d", hovercolor="#30363d")
btn_play  = Button(bax["play"],  "⏸ Pause", color="#21262d", hovercolor="#30363d")
btn_next  = Button(bax["next"],  "▶▶",       color="#21262d", hovercolor="#30363d")
btn_last  = Button(bax["last"],  "▶|",       color="#21262d", hovercolor="#30363d")
for b in [btn_first, btn_prev, btn_play, btn_next, btn_last]:
    b.label.set_color("#c9d1d9"); b.label.set_fontsize(9)

# ---------------------------------------------------------------------------
# State
# ---------------------------------------------------------------------------
state = {"fi": 0, "playing": True, "speed": args.speed, "last_wall": 0.0}

# ---------------------------------------------------------------------------
# Draw
# ---------------------------------------------------------------------------
def draw_main(fi):
    t    = frame_times[fi]
    snap = get_snap_at(t)
    pkts = get_pkts_near(t)

    # Vi tri hien tai cua tung node
    cur_pos = {i: get_pos(i, t) for i in range(N)}

    ax_main.cla()
    ax_main.set_facecolor(BG_INNER)
    ax_main.set_xlim(*XLIM)
    ax_main.set_ylim(*YLIM)
    ax_main.set_aspect("equal")
    ax_main.tick_params(colors="#8b949e", labelsize=7)
    for sp in ax_main.spines.values():
        sp.set_edgecolor("#30363d")
    ax_main.set_xlabel("X (m)", color="#8b949e", fontsize=8)
    ax_main.set_ylabel("Y (m)", color="#8b949e", fontsize=8)

    # Hard flush flash
    if any(abs(t - ft) < args.step for ft in flush_times):
        ax_main.set_facecolor("#1a0a0a")
        ax_main.text(0.5, 0.96, "⚡ HARD FLUSH",
                     transform=ax_main.transAxes, ha="center",
                     fontsize=11, color="#f85149", fontweight="bold", va="top",
                     bbox=dict(boxstyle="round,pad=0.3", facecolor="#2d0a0a",
                               alpha=0.9, edgecolor="#f85149"))

    # 1) Movement trails (duong di cua node)
    if HAS_POS and args.trail > 0:
        trail_step = args.step
        for i in range(N):
            if not snap[i]["active"]:
                continue
            trail_pts = []
            for k in range(args.trail, 0, -1):
                t_past = max(0.0, t - k * trail_step)
                px, py = get_pos(i, t_past)
                if px < 5000:   # bo qua gia tri teleport
                    trail_pts.append((px, py))
            tx, ty = get_pos(i, t)
            if tx < 5000:
                trail_pts.append((tx, ty))
            if len(trail_pts) >= 2:
                txs = [p[0] for p in trail_pts]
                tys = [p[1] for p in trail_pts]
                for k in range(len(trail_pts) - 1):
                    alpha = 0.05 + 0.35 * (k / max(1, len(trail_pts) - 1))
                    ax_main.plot(txs[k:k+2], tys[k:k+2], "-",
                                 color=TRAIL_C, alpha=alpha, lw=1.2, zorder=1)

    # 2) Radio range circles
    for i in range(N):
        if snap[i]["active"]:
            x, y = cur_pos[i]
            if x < 5000:
                ax_main.add_patch(plt.Circle((x, y), RADIO_R,
                    color="#ffffff", alpha=0.025, fill=True, zorder=0))
                ax_main.add_patch(plt.Circle((x, y), RADIO_R,
                    color="#ffffff", alpha=0.07, fill=False, lw=0.4, zorder=0))

    # 2) Cluster topology links:
    #    - GO <-> GM cung cum: GO co GM trong gmMembers
    #    - GO <-> NO: GO co GO khac trong goList (NO list)
    #    - GM <-> NM: GM co GM khac trong nmSet
    drawn_links = set()
    for i in range(N):
        if not snap[i]["active"]: continue
        xi, yi = cur_pos[i]
        if xi >= 5000: continue

        # GO -> cac GM trong gmMembers (lien ket quan ly cụm)
        if snap[i]["role"] == "GO":
            for gm_addr in snap[i]["gmMembers"]:
                gm_idx = addr_to_idx(gm_addr)
                if 0 <= gm_idx < N and snap[gm_idx]["active"]:
                    key = (min(i, gm_idx), max(i, gm_idx), "cluster")
                    if key not in drawn_links:
                        xg, yg = cur_pos[gm_idx]
                        if xg < 5000:
                            ax_main.plot([xi, xg], [yi, yg], "-",
                                         color="#2ecc71", alpha=0.35, lw=1.2, zorder=2)
                        drawn_links.add(key)

        # GM -> GO trong goList (lien ket nguoc)
        for go_addr in snap[i]["goList"]:
            go_idx = addr_to_idx(go_addr)
            if 0 <= go_idx < N and snap[go_idx]["active"]:
                key = (min(i, go_idx), max(i, go_idx), "cluster")
                if key not in drawn_links:
                    xg, yg = cur_pos[go_idx]
                    if xg < 5000:
                        ax_main.plot([xi, xg], [yi, yg], "-",
                                     color="#2ecc71", alpha=0.35, lw=1.2, zorder=2)
                    drawn_links.add(key)

        # GM -> NM (lien ket bien gioi lien cum)
        for nm_addr in snap[i]["nmSet"]:
            nm_idx = addr_to_idx(nm_addr)
            if 0 <= nm_idx < N and snap[nm_idx]["active"]:
                key = (min(i, nm_idx), max(i, nm_idx), "nm")
                if key not in drawn_links:
                    xn, yn = cur_pos[nm_idx]
                    if xn < 5000:
                        ax_main.plot([xi, xn], [yi, yn], "--",
                                     color="#f0a500", alpha=0.4, lw=1.0, zorder=2)
                    drawn_links.add(key)

    # 4) Packet arrows (giua vi tri thuc cua node)
    for (pt, src, dst, ptype, lbl) in pkts:
        if not (0 <= src < N and 0 <= dst < N): continue
        if not snap[src]["active"]: continue
        x0, y0 = cur_pos[src]
        x1, y1 = cur_pos[dst]
        if x0 >= 5000 or x1 >= 5000: continue
        age   = max(0.0, t - pt)
        alpha = max(0.12, 1.0 - age / (args.step * 3))
        color = PTYPE_COLOR.get(ptype, "#8b949e")
        ls    = PTYPE_LS.get(ptype, "-")
        ax_main.annotate("",
            xy=(x1, y1), xytext=(x0, y0),
            arrowprops=dict(arrowstyle="->", color=color, lw=2.0,
                            alpha=alpha, linestyle=ls, mutation_scale=14),
            zorder=5)
        mx, my = (x0 + x1) / 2, (y0 + y1) / 2
        ax_main.text(mx, my, ptype, fontsize=5, color=color, alpha=alpha,
                     ha="center", va="center", zorder=6,
                     bbox=dict(boxstyle="round,pad=0.1",
                               facecolor=BG_INNER, alpha=0.5, edgecolor="none"))

    # 5) Nodes
    for i in range(N):
        x, y = cur_pos[i]
        st   = snap[i]

        if x >= 5000 or not st["active"]:
            # Node ra ngoai vung (teleport / out of range)
            # Hien thi o vi tri cuoi truoc khi bi teleport neu co
            last_valid = None
            if i in pos_log:
                for (pt, px, py) in reversed(pos_log[i]):
                    if pt <= t and px < 5000:
                        last_valid = (px, py); break
            if last_valid:
                ax_main.plot(*last_valid, "x", ms=16, color=INACTIVE_C,
                             markeredgewidth=2.8, zorder=4)
                ax_main.text(last_valid[0], last_valid[1] + 12,
                             f"n{i} OUT", ha="center", va="bottom",
                             fontsize=6, color=INACTIVE_C, zorder=5)
            continue

        role  = st["role"]
        color = ROLE_COLOR.get(role, ROLE_COLOR["unknown"])

        # Glow khi co packet event
        if any(s == i or d == i for (_, s, d, _, _) in pkts):
            ax_main.add_patch(plt.Circle((x, y), RADIO_R * 0.12,
                color=color, alpha=0.25, zorder=3))

        # Node shape
        if role == "GO":
            ax_main.plot(x, y, "*", ms=16, color=color,
                         markeredgecolor="white", markeredgewidth=0.7, zorder=4)
        elif role == "ORPHAN":
            ax_main.plot(x, y, "D", ms=11, color=color,
                         markeredgecolor="white", markeredgewidth=0.7, zorder=4)
        else:
            ax_main.plot(x, y, "o", ms=12, color=color,
                         markeredgecolor="white", markeredgewidth=0.6, zorder=4)

        # Silent ring
        if st["isSilent"] and role == "GM":
            ax_main.plot(x, y, "o", ms=19, markerfacecolor="none",
                         markeredgecolor="white", markeredgewidth=1.3,
                         alpha=0.4, zorder=3)

        # Velocity vector (neu co pos log)
        if HAS_POS and i in pos_log and len(pos_log[i]) >= 2:
            dt = args.step
            x_prev, y_prev = get_pos(i, max(0, t - dt))
            vx = (x - x_prev) / dt
            vy = (y - y_prev) / dt
            spd = math.hypot(vx, vy)
            if spd > 0.5:   # chi ve neu dang di chuyen
                scale = min(RADIO_R * 0.6, spd * 0.8)
                ax_main.annotate("",
                    xy=(x + vx / spd * scale, y + vy / spd * scale),
                    xytext=(x, y),
                    arrowprops=dict(arrowstyle="-|>", color=color,
                                    lw=1.2, alpha=0.5, mutation_scale=8),
                    zorder=3)

        # Label
        role_lbl = f"\n{role}" if role in ("GO", "ORPHAN") else ""
        rt_n     = len(st["routes"])
        rt_lbl   = f"\n[{rt_n}rt]" if rt_n > 0 else ""
        lbl_off  = RADIO_R * 0.18
        ax_main.text(x, y + lbl_off,
                     f"n{i}{role_lbl}{rt_lbl}",
                     ha="center", va="bottom", fontsize=6,
                     color="white", zorder=5, linespacing=1.3)

    # 6) SRC / DST highlight
    sx, sy = cur_pos[SRC_IDX]
    dx, dy = cur_pos[DST_IDX]
    if sx < 5000:
        ax_main.plot(sx, sy, "s", ms=22, color="none",
                     markeredgecolor="#f0a500", markeredgewidth=2.5, zorder=6)
        ax_main.text(sx, sy - RADIO_R * 0.25, "SRC",
                     ha="center", fontsize=8, color="#f0a500",
                     fontweight="bold", zorder=6)
    if dx < 5000:
        ax_main.plot(dx, dy, "s", ms=22, color="none",
                     markeredgecolor="#f85149", markeredgewidth=2.5, zorder=6)
        ax_main.text(dx, dy - RADIO_R * 0.25, "DST",
                     ha="center", fontsize=8, color="#f85149",
                     fontweight="bold", zorder=6)

    # 7) Legend
    ax_main.legend(handles=LEGEND_H, loc="upper left", fontsize=6,
                   facecolor="#161b22", edgecolor="#30363d",
                   labelcolor="white", framealpha=0.92)

    # 8) Stats
    n_go  = sum(1 for i in range(N) if snap[i]["role"]=="GO"  and snap[i]["active"])
    n_gm  = sum(1 for i in range(N) if snap[i]["role"]=="GM"  and snap[i]["active"])
    n_sil = sum(1 for i in range(N) if snap[i]["isSilent"]     and snap[i]["active"])
    n_off = sum(1 for i in range(N) if not snap[i]["active"])
    n_rt  = sum(len(snap[i]["routes"]) for i in range(N))
    ax_main.text(0.01, 0.01,
                 f"GO={n_go}  GM={n_gm}  Silent={n_sil}  "
                 f"Inactive={n_off}  RouteEntries={n_rt}",
                 transform=ax_main.transAxes, fontsize=7.5,
                 color="#c9d1d9", va="bottom",
                 bbox=dict(boxstyle="round,pad=0.4", facecolor="#161b22",
                           alpha=0.88, edgecolor="#30363d"))

    mode_str = "waypoint" if HAS_POS else "constant"
    play_str = "▶ PLAY" if state["playing"] else "⏸ PAUSE"
    ax_main.set_title(
        f"DPCR  |  t={t:.2f}s/{T_MAX:.1f}s  |  "
        f"nodes={N}  mobility={mode_str}  "
        f"[{play_str}  {state['speed']:.1f}x]",
        color="#c9d1d9", fontsize=10, pad=6, loc="left")


def draw_info(fi):
    t    = frame_times[fi]
    snap = get_snap_at(t)
    pkts = get_pkts_near(t, window=5.0)

    ax_info.cla()
    ax_info.set_facecolor(BG_INNER)
    ax_info.set_xlim(0, 1); ax_info.set_ylim(0, 1)
    ax_info.axis("off")

    # PDR block
    n_sent = sum(1 for pt in data_sent_times if pt <= t)
    n_recv = sum(1 for pt in data_recv_times if pt <= t)
    pdr    = (n_recv / n_sent * 100) if n_sent > 0 else 0.0
    pdr_color = "#3fb950" if pdr >= 50 else ("#f0a500" if pdr >= 25 else "#f85149")
    ax_info.text(0.05, 0.98, f"PDR  n{SRC_IDX} → n{DST_IDX}",
                 color="#8b949e", fontsize=7.5, va="top", fontweight="bold")
    ax_info.text(0.05, 0.94,
                 f"Sent={n_sent}  Recv={n_recv}  PDR={pdr:.0f}%",
                 color=pdr_color, fontsize=8.5, va="top", fontweight="bold")
    ax_info.axhline(0.895, color="#30363d", lw=0.7, xmin=0.02, xmax=0.98)

    ax_info.text(0.05, 0.875, "Events (newest first)",
                 color="#8b949e", fontsize=7.0, va="top", fontweight="bold")
    ax_info.axhline(0.845, color="#30363d", lw=0.7, xmin=0.02, xmax=0.98)
    # Toan bo events tu dau den t, moi nhat len tren, cu xuong duoi
    all_past = [(pt, s, d, tp, lb) for (pt, s, d, tp, lb) in pkt_events if pt <= t]
    all_past.sort(key=lambda x: x[0], reverse=True)
    y_pos = 0.815
    for (pt, src, dst, tp, lb) in all_past[:22]:
        color = PTYPE_COLOR.get(tp, "#8b949e")
        txt   = f"+{pt:6.1f}s  n{src}→n{dst}  {tp}"
        if lb: txt += f"  {lb}"
        ax_info.text(0.04, y_pos, txt,
                     color=color, fontsize=5.8, va="top",
                     fontfamily="monospace")
        y_pos -= 0.038
        if y_pos < 0.12: break
    ax_info.axhline(0.1, color="#30363d", lw=0.7, xmin=0.02, xmax=0.98)
    ax_info.text(0.05, 0.095, "Node positions:",
                 color="#8b949e", fontsize=6, va="top", fontweight="bold")
    yp2 = 0.06
    for i in range(min(N, 8)):
        x, y = get_pos(i, t)
        if x < 5000:
            role  = snap[i]["role"]
            color = ROLE_COLOR.get(role, ROLE_COLOR["unknown"])
            ax_info.text(0.05, yp2,
                         f"n{i} ({x:.1f},{y:.1f}m)  {role}",
                         color=color, fontsize=5.5, va="top",
                         fontfamily="monospace")
            yp2 -= 0.03
            if yp2 < 0.01: break


def draw_timeline(fi):
    t = frame_times[fi]
    ax_tl.cla()
    ax_tl.set_facecolor(BG_INNER)
    ax_tl.set_xlim(0, T_MAX); ax_tl.set_ylim(0, 1)
    ax_tl.set_yticks([])
    ax_tl.tick_params(colors="#8b949e", labelsize=7)
    for sp in ax_tl.spines.values():
        sp.set_edgecolor("#30363d")
    ax_tl.set_xlabel("Time (s)", color="#8b949e", fontsize=7, labelpad=1)

    ax_tl.axhspan(0, 1, color="#21262d", alpha=0.5)
    for ft in set(flush_times):
        ax_tl.axvline(ft, color="#f85149", alpha=0.7, lw=1.5, zorder=3)
    for (pt, src, dst, tp, lb) in pkt_events:
        c = PTYPE_COLOR.get(tp, "#8b949e")
        ax_tl.plot(pt, 0.5, "|", color=c, alpha=0.3, ms=7, zorder=2)
    ax_tl.axvspan(0, t, alpha=0.12, color="#f0a500", zorder=1)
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
    if k == " ":      on_play(None)
    elif k == "right":on_next(None)
    elif k == "left": on_prev(None)
    elif k == "home": on_first(None)
    elif k == "end":  on_last(None)

sl_time.on_changed(on_time_slider)
sl_spd.on_changed(on_speed_slider)
btn_play.on_clicked(on_play)
btn_prev.on_clicked(on_prev)
btn_next.on_clicked(on_next)
btn_first.on_clicked(on_first)
btn_last.on_clicked(on_last)
fig.canvas.mpl_connect("key_press_event", on_key)

# ---------------------------------------------------------------------------
# Auto-play loop bang FuncAnimation
# ---------------------------------------------------------------------------
def tick(_):
    if not state["playing"]:
        return
    now = time.monotonic()
    spd = max(0.1, state["speed"])
    if now - state["last_wall"] < args.step / spd:
        return
    state["last_wall"] = now
    fi = (state["fi"] + 1) % N_FRAMES   # loop tu dau
    state["fi"] = fi
    redraw(fi)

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
