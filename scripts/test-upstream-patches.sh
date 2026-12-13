#!/usr/bin/env bash
#
# 出货模块用的上游 rtw88 补丁集，必须能在"钉死的那棵树上"按顺序干净应用。
#
# 这个检查存在的理由：补丁打不上时，模块构建脚本会**回退**到打了补丁的
# staging 模块（那棵树有已知的永久卡死路径），构建不会红，只是打一条
# warning —— 直到镜像守卫那一步才失败，而且失败信息离真正的原因很远。
# 所以这里把"补丁能不能打上"单独拎出来，变成一道**阻断性**的检查：
# 它只需主机 C 编译器，无需内核头，几秒钟就能给出确切答案。
#
# 用法：
#   bash scripts/test-upstream-patches.sh
#   bash scripts/test-upstream-patches.sh --sha <commit> --work <目录>
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

BUILD_SCRIPT="$SCRIPT_DIR/build-rtw88-8723bs-module.sh"
PATCH_DIR="${PATCH_DIR:-$REPO_ROOT/patches/rtw88-upstream}"

# 打补丁的逻辑只有一份：构建脚本和这个自测脚本共用。
. "$SCRIPT_DIR/lib/patch-tree.sh"

SHA=""
WORK=""
while [ $# -gt 0 ]; do
    case "$1" in
        --sha)  SHA="$2"; shift 2 ;;
        --work) WORK="$2"; shift 2 ;;
        --patch-dir) PATCH_DIR="$2"; shift 2 ;;
        *) echo "用法：$0 [--sha <commit>] [--work <目录>] [--patch-dir <目录>]" >&2; exit 2 ;;
    esac
done

log()  { printf '[upstream-patches] %s\n' "$*"; }
fail() { printf '[upstream-patches] ::error::%s\n' "$*" >&2; exit 1; }

# 版本号必须和构建脚本用的一致 —— 两边分叉的话，测的就不是出货的那棵树。
if [ -z "$SHA" ]; then
    SHA="$(sed -n 's/^UPSTREAM_REF="\([0-9a-f]\{40\}\)".*/\1/p' "$BUILD_SCRIPT" | head -1)"
fi
[ -n "$SHA" ] || fail "在 $BUILD_SCRIPT 里找不到 UPSTREAM_REF"
log "上游树：$SHA"
log "补丁目录：$PATCH_DIR"

# ---------- 1. 补丁路径必须是 rtw88 目录内的相对路径 ----------
#
# 构建脚本把 rtw88 目录里的 .c/.h 平铺到一个目录，再在那个目录里
# `patch -p1`。所以补丁里的路径必须是相对 rtw88 根的短路径
# （a/sdio.c），不能是内核树里的完整路径
# （a/drivers/net/wireless/realtek/rtw88/sdio.c）—— 后者会被剥掉一层
# 之后找不到文件，补丁直接打不上。
for p in "$PATCH_DIR"/*.patch; do
    [ -f "$p" ] || continue
    if grep -qE '^(diff --git |\+\+\+ |--- )a?/?drivers/net/wireless/realtek/rtw88/' "$p"; then
        fail "$(basename "$p") 里的路径带了内核树前缀；补丁是打在平铺后的 rtw88 目录上的，路径必须相对 rtw88 根"
    fi
done

# ---------- 2. 取钉死那棵树里补丁要碰的文件 ----------
#
# 只取补丁真正涉及的文件：构建脚本只需要那几个文件就能判断补丁能不能打上。
FILES="$(sed -n 's|^+++ b/\([a-zA-Z0-9_.-]*\.[ch]\)$|\1|p' "$PATCH_DIR"/*.patch | sort -u)"
[ -n "$FILES" ] || fail "补丁集没有修改任何 rtw88 源文件"
BASE_URL="https://raw.githubusercontent.com/torvalds/linux/$SHA/drivers/net/wireless/realtek/rtw88"

if [ -z "$WORK" ]; then
    WORK="$(mktemp -d "${TMPDIR:-/tmp}/qm1-upstream-patches.XXXXXX")"
    CLEANUP=1
else
    mkdir -p "$WORK"
    CLEANUP=0
fi
cleanup() { if [ "$CLEANUP" = "1" ]; then rm -rf "$WORK"; fi; }
trap cleanup EXIT

for f in $FILES; do
    out="$WORK/$f"
    if [ ! -s "$out" ]; then
        ok=0
        for _attempt in 1 2 3; do
            if curl -fsSL --retry 3 --retry-delay 2 -o "$out" "$BASE_URL/$f"; then
                ok=1
                break
            fi
            sleep 3
        done
        [ "$ok" = "1" ] || fail "取不到 $BASE_URL/$f"
    fi
done
log "已取到 $(printf '%s\n' "$FILES" | wc -l | tr -d ' ') 个源文件"

# ---------- 3. 按顺序应用 ----------
#
# 这里调用的是**构建脚本用的同一个函数**（scripts/lib/patch-tree.sh）。
# 之前两边各写了一份：构建脚本先把整个补丁集在未打补丁的树上 dry-run 一遍
# 再统一打，这个自测脚本是边 dry-run 边打 —— 于是出现了只有构建才会踩的
# 坑（照着前面补丁的结果写的补丁，在 dry-run 阶段必然失败，构建只 warn
# 就回退到 staging 驱动）。测的就得是出货那条路。
if ! apply_patches "$WORK" "$PATCH_DIR" "upstream"; then
    fail "补丁集打不上（上面是 patch 的原话）"
fi

# ---------- 4. 结果必须符合我们写这份补丁的目的 ----------
check() {  # check <说明> <文件> <正则>
    grep -qE "$3" "$2" || fail "$1（$2 里没找到 $3）"
}
check "8723B 的空间流数没有固定成 1" "$WORK/rtw8723b.c" 'hw_cap\.nss = 1;'
check "8723B 的天线数没有固定成 1" "$WORK/rtw8723b.c" 'hw_cap\.ant_num = 1;'
check "eFuse 回调没有收到物理映射" "$WORK/efuse.c" 'ops->read_efuse\(rtwdev, log_map, phy_map\)'
check "8723B 未从物理 eFuse 读取封装" "$WORK/rtw8723b.c" 'rtw8723b_read_package_type\(rtwdev, phy_map\);'
check "8723B 未保留未知封装的默认值" "$WORK/rtw8723b.c" 'hal->pkg_type = RTW8723B_PACKAGE_DEFAULT;'
check "未读取芯片变体" "$WORK/rtw8723b.c" 'rtw8723b_read_chip_variant\(rtwdev, phy_map\);'
bash "$SCRIPT_DIR/test-rtw88-width.sh" "$WORK"
if grep -q 'channel_invalid' "$WORK/rtw8723b.c"; then
    fail "8723B 仍然在 query_phy_status 里设 channel_invalid —— 接收频率会被写成中心信道，40 MHz 下会被 mac80211 拒收"
fi
check "SDIO 的超长 RX 包守卫不在" "$WORK/sdio.c" 'oversized RX packet'
check "SDIO 未在 RX FIFO 失败时终止中断循环" "$WORK/sdio.c" 'if \(rtw_sdio_rxfifo_recv\(rtwdev, rx_len\)\)'
awk '
    /^static int rtw_sdio_rxfifo_recv\(/ { inside = 1 }
    inside && /rx_len > chip->rxff_size/ { guard = NR }
    inside && guard && /return -EMSGSIZE;/ { reject = NR }
    inside && /sdio_align_size|dev_alloc_skb|rtw_sdio_read_port/ {
        ok = guard && reject > guard && NR > reject
        exit
    }
    /^}/ { inside = 0 }
    END { exit !ok }
' "$WORK/sdio.c" || fail "SDIO 未在对齐、分配和读端口前拒绝超出 FIFO 的请求"
_rx_validate_line="$(grep -n 'if (unlikely(!rtw_sdio_rx_valid' "$WORK/sdio.c" | cut -d: -f1 || true)"
_rx_decode_line="$(grep -n 'ret = rtw_rx_query_rx_desc' "$WORK/sdio.c" | cut -d: -f1 || true)"
if [ -z "$_rx_validate_line" ] || [ -z "$_rx_decode_line" ] ||
   [ "$_rx_validate_line" -ge "$_rx_decode_line" ]; then
    fail "SDIO 必须在解析描述符、PHY 信息和帧头之前检查长度"
fi

# LPS 恢复的故障判定和完整重启路径只在 PCIe 上启用。
awk '
    /rtw_hci_type[(]rtwdev[)] == RTW_HCI_TYPE_PCIE[)]/ { pcie = NR }
    /ps_hang_cnt >= RTW_PS_HANG_MAX_CNT/ { threshold = NR }
    /rtw_fw_recovery[(]rtwdev[)];/ {
        calls++
        if (!pcie || threshold != pcie + 2 || NR != threshold + 1)
            bad = 1
    }
    END { exit calls != 1 || bad }
' "$WORK/ps.c" || fail "LPS 恢复必须由 PCIe 和连续失败阈值保护"
check "RTL8723BS 缺少 BAR 接收过滤位" "$WORK/rtw8723x.c" 'rxfltmap1 [|]= WLAN_RX_FILTER1_BAR;'
check "SDIO 没有限制 DTIM high queue" "$WORK/sdio.c" 'queue == RTW_TX_QUEUE_HI0 && !rtw_tx_bmc_use_hiq\(rtwdev, skb\)'
check "DTIM high queue 没有回退到 AC 队列" "$WORK/sdio.c" 'queue = rtw_tx_ac_to_hwq\(q_map\);'
check "high queue budget 未初始化" "$WORK/main.c" 'rtwdev->hiq_budget = RTW_TX_HIQ_BUDGET_MAX;'
check "high queue budget 没有同步保护" "$WORK/tx.c" 'spin_lock_irqsave\(&rtwdev->hiq_lock, flags\);'
check "high queue 未限制为 DTIM 帧" "$WORK/tx.c" 'info->flags & IEEE80211_TX_CTL_SEND_AFTER_DTIM'
check "high queue 未限制协议" "$WORK/tx.c" 'rtw_tx_bmc_needs_dtim\(skb\)'
check "high queue 未消耗预算" "$WORK/tx.c" 'rtw_tx_hiq_take_budget\(rtwdev\)'
_lps_line="$(grep -n 'rtw_fw_recovery(rtwdev);' "$WORK/ps.c" | head -1 | cut -d: -f1 || true)"
_warn_line="$(grep -n 'firmware failed to leave lps state' "$WORK/ps.c" | head -1 | cut -d: -f1 || true)"
[ -n "$_lps_line" ] || fail "ps.c 里找不到 rtw_fw_recovery() 调用"
[ -n "$_warn_line" ] || fail "ps.c 里找不到 'firmware failed to leave lps state' 的告警"
if [ "$_lps_line" -le "$_warn_line" ]; then
    fail "固件恢复（第 $_lps_line 行）不在告警（第 $_warn_line 行）之后 —— 走不到那条路径"
fi

# RX SNR 不能被除两遍：否则自检读到的信噪比全是错的。
if grep -qE 'pkt_stat->rx_snr\[RF_PATH_A\] = \(s8\)\(phy_status->path_rxsnr\[RF_PATH_A\] / 2\)' "$WORK/rtw8723b.c"; then
    fail "8723B 的 RX SNR 仍然被除两遍 —— 链路质量统计会全是错的"
fi
check "8723B 的 RX SNR 没有保留原始值" "$WORK/rtw8723b.c" 'pkt_stat->rx_snr\[RF_PATH_A\] = phy_status->path_rxsnr\[RF_PATH_A\];'

# CAM 表满了也要能删掉旧密钥：AP 换密钥或重连时用得上。
_setkey_line="$(grep -n 'case SET_KEY:' "$WORK/mac80211.c" | head -1 | cut -d: -f1 || true)"
_cam_line="$(grep -n 'rtw_sec_get_free_cam(sec)' "$WORK/mac80211.c" | head -1 | cut -d: -f1 || true)"
[ -n "$_setkey_line" ] || fail "mac80211.c 里找不到 case SET_KEY:"
[ -n "$_cam_line" ] || fail "mac80211.c 里找不到 CAM 槽位分配"
if [ "$_cam_line" -lt "$_setkey_line" ]; then
    fail "CAM 槽位分配（第 $_cam_line 行）还在 case SET_KEY（第 $_setkey_line 行）之前 —— CAM 表满时删不掉旧密钥"
fi

# RX 状态必须在频率更新之后才拷给 mac80211，否则前面修的频率对不上。
_rx_line="$(grep -n 'IEEE80211_SKB_RXCB(skb) = \*rx_status' "$WORK/sdio.c" | head -1 | cut -d: -f1 || true)"
_freq_line="$(grep -n 'rtw_update_rx_freq_for_invalid' "$WORK/sdio.c" | head -1 | cut -d: -f1 || true)"
[ -n "$_rx_line" ] || fail "sdio.c 里找不到 RX 状态的拷贝"
[ -n "$_freq_line" ] || fail "sdio.c 里找不到 rtw_update_rx_freq_for_invalid"
if [ "$_rx_line" -le "$_freq_line" ]; then
    fail "RX 状态的拷贝（第 $_rx_line 行）在频率更新（第 $_freq_line 行）之前 —— 修好的频率到不了 mac80211"
fi

bash "$SCRIPT_DIR/test-rtw88-rx-tail.sh" "$WORK"
bash "$SCRIPT_DIR/test-rtw88-stop.sh" "$WORK"
bash "$SCRIPT_DIR/test-rtw88-tx.sh" "$WORK"
bash "$SCRIPT_DIR/test-rtw88-ports.sh" "$WORK"
bash "$SCRIPT_DIR/test-rtw88-scan-pm.sh" "$WORK"

# TX credit experiments are kept for comparison, never shipped. Replay
# their original test only in a private copy, not the tree under test.
if grep -Eq 'rtw_sdio_(credit_wait_us|retry_before_tick)' "$WORK/sdio.c"; then
    fail "unexpected TX credit experiment in the shipping SDIO path"
fi
(
    credit_tree="$(mktemp -d)"
    trap 'rm -rf "$credit_tree"' EXIT
    cp "$WORK/sdio.c" "$WORK/main.h" "$credit_tree/"
    apply_patches "$credit_tree" "$PATCH_DIR/experiments" "credit experiments"
    bash "$SCRIPT_DIR/test-rtw88-credit.sh" "$credit_tree"
)
bash "$SCRIPT_DIR/test-rtw88-rx-length.sh" "$WORK"

log "补丁集全部应用成功，结果也符合预期"
