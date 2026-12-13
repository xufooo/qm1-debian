# rtw88 (upstream tree) — patches for the RTL8723BS module

These patches are applied to the **upstream** rtw88 tree before it is
compiled into the single out-of-tree module `rtw88_qm1`.

* Base tree: `torvalds/linux` at
  `05441d697f7f9a927264f4058cbbc6a03dfcac9d` (a master snapshot of
  2026-11-03), directory `drivers/net/wireless/realtek/rtw88/`.
* Apply the patches in numeric order with GNU patch
  (`patch --batch --forward -p1 < 0001-*.patch`, then the remaining patches).
  `scripts/build-rtw88-8723bs-module.sh` does this and refuses to build when
  one of them is missing — a missing patch would still produce a module that
  loads and still brings the interface up, but silently without the fix.
* Upstream commit IDs are recorded in the patch header or description.
* **The paths inside a patch are relative to the rtw88 directory**
  (`a/sdio.c`, `a/rtw8723b.c`), *not* to the kernel tree.  The build
  script copies the rtw88 sources into one flat directory and applies the
  patches there with `-p1`, so a path like
  `a/drivers/net/wireless/realtek/rtw88/sdio.c` would be stripped down to
  a path that does not exist in that directory and the patch would not
  apply.  This is checked by `scripts/test-upstream-patches.sh`.

## Why the snapshot does not already contain them

The snapshot contains the whole RTL8723B/RTL8723BS support series
(2026-09-09 … 2026-10-06), merged through
`1f8e4308755e` ("Merge tag 'rtw-next-2026-10-08'").  Upstream's
maintainer tree (`pkshih/rtw`, branch `rtw-next`) kept working on the
chip afterwards, and master did not merge any of that.  So every 8723B
fix from **2026-10-09 onwards is missing** from the tree we ship — about
four weeks of upstream work on exactly this chip.

## 0001 — adapt the mac80211 glue to Linux 6.12

* Local patch (no upstream equivalent).
* The upstream rtw88 tree uses the multi-radio (`radio_idx`) and MLO
  (`link_sta_rc_update`) mac80211 callbacks and the `sdio_driver.shutdown`
  hook, none of which exist in Linux 6.12.  This patch adapts the glue so
  the tree compiles against the Debian 13 kernel.

## 0002 — sdio: reject oversized RX packets

* Upstream: `83ca360e85280ecaf0ded1b84d184a2839fea20f`
  ("wifi: rtw88: sdio: reject oversized RX packets", Luka Gejak, 2026-10-09).
* `rtw_sdio_rxfifo_recv()` takes the last-entry path when the RX descriptor
  claims more data than `rx_len`.  The skb then goes to `rtw_sdio_rx_skb()`,
  which calls `skb_put()` with `pkt_len` without checking it against the
  space that is left — a bad descriptor overflows the skb.
* We carry it because the QM1's RTL8723BS is an SDIO device and its **only**
  network link: an RX path that can corrupt kernel memory is not an
  acceptable risk on the machine that carries the SSH session and the
  provisioning download.  Eight lines, self-contained.

## 0003 — sdio: copy the RX status after updating the frequency

* Upstream: `c76f73c36343` ("wifi: rtw88: sdio: copy RX status after
  updating the frequency", 2026-10-09).
* Moves `*IEEE80211_SKB_RXCB(skb) = *rx_status;` from before
  `rtw_update_rx_freq_for_invalid()` to after it — which is what the PCI
  and USB transports already do.  Upstream's note that "SDIO is
  unaffected" only holds before this change: without it, the corrected
  frequency never reaches mac80211 on the SDIO path.
* We carry it because 0004 changes the frequency on exactly this path, and
  0003 is what makes the change reach mac80211.

## 0004 — 8723b: do not set `channel_invalid` in `query_phy_status()`

* Upstream: `1cca8775c2e5` ("wifi: rtw88: 8723b: don't set channel_invalid
  in query_phy_status()", 2026-10-09).
* The 8723B PHY status does not report the channel, so the driver used to
  mark it invalid.  `rtw_update_rx_freq_for_invalid()` then replaces the
  received frame's frequency with `rtwdev->hal.current_channel` — the
  **center** channel, not the primary one.  On a 40 MHz connection mac80211
  is handed a frequency it rejects in `ieee80211_rx_beacon_freq_valid()`
  and reports **beacon loss**.
* We carry it because beacon loss is one of the ways the original
  complaint ("网络断流") shows up, and the QM1 has no second link to fall
  back to.

## 0005 — 8723b: always report a single spatial stream

* Upstream: `b490cf696ff7` ("wifi: rtw88: 8723b: always report a single
  spatial stream", 2026-10-20).
* Upstream changed `efuse->hw_cap.nss` / `ant_num` to a fixed 1.  The
  effect on our tree is the same as the previous expression
  (`max_t(u8, rtwdev->hal.rf_path_num, 1)`) for this module, but we take
  the upstream version so the tree matches what upstream runs.

## 0034 — Detect the 8723B variant and negotiate channel width

This replaces the retired 0006 blanket HT20 restriction. Following
[upstream 10d1312f2f19](https://github.com/torvalds/linux/commit/10d1312f2f19),
bits 5:4 of physical eFuse byte 0x1fb identify the variant. Only the
SDIO RTL8703AS (2) loses HT40. Package bits 2:0 are independent.
The AP, regulatory rules and mac80211 determine the negotiated width.

## 0007 — Limit LPS firmware recovery to PCIe

The original local backport of `dc16902cad9c` scheduled recovery for
SDIO after an LPS leave failure. The recovery worker clears CAM keys
from mac80211's non-sleepable key-iteration context. SDIO register
access can sleep there. Backport `27fdc67865bd` to gate recovery on PCIe
and consecutive C2H failures. Keep the failure warning and register
fallback on all transports. A sleep-safe SDIO
firmware recovery still needs its own implementation.

[Upstream recovery review](https://lore.kernel.org/linux-wireless/?q=m%3A20261113034704.21283-1-skalpesh942*)

## 0008 — 8723b: avoid converting RX SNR twice

Carried from upstream rtw-next commit `1d72d0db9111` (Hungyu Lin,
2026-10-10).

`rtw8723b_query_phy_status_ofdm()` divided the reported SNR by two when
filling `pkt_stat->rx_snr` and shifted it again when updating
`dm_info->rx_snr`, so every SNR the driver reported — and the averages
derived from it — was half of what the chip measured.  The fix stores the
raw report and converts once, the way the other chip drivers do.

We care because the on-device self-check reads these statistics to judge
link quality.

## 0009 — allow key removal when the CAM table is full

Carried from upstream rtw-next commit `b60ee9891e40` (Hungyu Lin,
2026-10-19).

`rtw_ops_set_key()` looked for a free CAM entry *before* it looked at the
command.  Once every pairwise entry was in use, `DISABLE_KEY` returned
`-ENOSPC` without clearing the entry that was already there, so the old
key could never be removed from the hardware — for example when the AP
rekeys, or when we reconnect after the link dropped.  Upstream moves the
allocation into `SET_KEY` only; `DISABLE_KEY` reuses the existing
`key->hw_key_idx`.

## 0011/0012 — Select the RTL8723B RF table by package type

`ec2baa4c9317` passes the existing physical eFuse buffer to the chip
callback. `51abe866522f` reads bits 2:0 at address `0x1fb` to set the
package type used by the RF table matcher. Unrecognized values select the
default package, as upstream does. The QM1-specific 20 MHz policy still
applies, so the variant-specific bandwidth patch `10d1312f2f19` is omitted.

## 0013/0014 — Check SDIO receive entries before decoding

0013 brings in the receive error propagation from Alastair D'Silva's
[reviewed rtw-next v11 patch](https://lkml.rescloud.iu.edu/hypermail/linux/kernel/2611.2/04856.html).
Allocation, read and descriptor failures exit the RX loop without
charging the failed request against the byte budget. The RTL8723BS
interrupt acknowledgement still follows the existing 8051 path.

0014 moves the size checks ahead of the common RX parser. With 0002
alone, the parser can inspect PHY information and frame headers before
the FIFO code checks how many bytes were received. The SDIO guard now
checks the descriptor, its offset and payload, and the firmware event or
802.11 header before decoding. It uses the actual aggregate length before
SDIO block padding. This fixes a separate receive-path defect. The cause
of the observed TID 5 sequence gaps is still undetermined.

## 0015 — Forward BAR frames on RTL8723BS

BAR frames advance mac80211's RX reorder window. The default filter only
passes PS-Poll. The RTL8723BS-only change adds the BAR subtype to the
cached normal-mode filter. QM1 A/B tracing verified delivery and a lower
rate of TID 5 reorder timeouts. A missing frame can still time out when
the peer sends no BAR.

## 0016 — Unwind firmware recovery state

Backport the first two patches of the reviewed recovery series. Clear
the restarting flag after start failure and during stop. Check whether
the station was already removed before repeating teardown, and clear
freed rate-mask state before the object can be reused.

[Upstream recovery review](https://lore.kernel.org/linux-wireless/?q=m%3A20261113034704.21283-1-skalpesh942*)

## 0017 — Quiesce SDIO TX when stopping the interface

Backport `07eb79021ca5` from rtw-next. Stop IRQ processing and delayed
TX work before power-down. Drain pending SKBs and reset queue back-pressure
on restart. This applies to the RTL8723BS and keeps its existing 8051
receive interrupt acknowledgement.

[Maintainer acceptance](https://lists.openwall.net/linux-kernel/2026/11/18/216)

## 0018–0021 — Finish firmware recovery and pending TX cleanup

Carry the maintainer-accepted December recovery series. Free old beacon
and reserved page entries when mac80211 adds an interface again. Return
purged TX-report SKBs to mac80211 through its drop path so pending ACK
references are released, preserving the 6.12 timer accessor. Collect
stations without allocations and run sleepable station cleanup outside
the RCU iterator.

[Maintainer acceptance](https://lore-kernel.gnuweeb.org/linux-wireless/d0a9ebed-77e6-411c-92ed-3a10f06478cf%40RTKEXHMBS05.realtek.com.tw/)

## Known gaps — upstream fixes that are not in this tree

The pinned snapshot is a static commit, so it will never pick up later
upstream work by itself.  This is the list of the rtw-next commits that
touch `drivers/net/wireless/realtek/rtw88` between the merge point of
our snapshot (`1f8e4308755e`, "rtw-next-2026-10-08") and 2026-11-03,
and what we did about each one:

| Upstream commit | Date | Subject | Status |
| --- | --- | --- | --- |
| `dc16902cad9c` | 2026-11-03 | ps: trigger firmware recovery when failing to leave LPS state | **carried with PCIe guard** (0007) |
| `1d72d0db9111` | 2026-10-10 | 8723b: avoid converting RX SNR twice | **carried** (0008) |
| `b60ee9891e40` | 2026-10-19 | allow key removal when the CAM table is full | **carried** (0009) |
| `1cca8775c2e5` | 2026-10-09 | 8723b: don't set `channel_invalid` in `query_phy_status()` | **carried** (0004) |
| `83ca360e8528` | 2026-10-09 | sdio: reject oversized RX packets | **carried** (0002) |
| `c76f73c36343` | 2026-10-09 | sdio: copy RX status after updating the frequency | **carried** (0003) |
| `b490cf696ff7` | 2026-10-20 | 8723b: always report a single spatial stream | **carried** (0005) |
| `ec2baa4c9317`, `51abe866522f` | 2026-10-20 | efuse: pass the physical map and read the package type | **carried** (0011/0012) |
| `10d1312f2f19` | 2026-10-20 | efuse: read the chip variant to limit channel width | backported as 0034 |
| `04c998418722` | 2026-11-03 | pci: add DMI quirk for HP Laptop 15s-fr5xxx | not applicable (PCI) |
| `62e69ef45567` | 2026-11-02 | usb: don't report the aggregation buffer as a frame | not applicable (USB) |
| `6ac7db1cea43` | 2026-10-23 | pci: wake the TX queues after restart_hw and interface up | not applicable (PCI) |
| `72fa55807619` | 2026-10-19 | usb: drop RX frames received before the device is started | not applicable (USB) |
| `a0756232e960` | 2026-10-13 | usb: download the reserved page synchronously | not applicable (USB) |
| `f65d7df159a2` | 2026-10-09 | pci: preserve the RX ring DMA address on cleanup | not applicable (PCI) |
| `b0435910e47d` | 2026-10-11 | 8822b: relax the ETSI EDCCA threshold on 2.4 GHz | not applicable (other chip) |
| `c3ae9e68e138` | 2026-10-10 | 8703b: avoid converting RX SNR twice | not applicable (other chip) |
| `49a8e00e0db8` | 2026-10-13 | mac80211: replace `ieee80211_iter_keys_rcu()` | not applicable (newer mac80211 API than 6.12) |

The comparison was refreshed on 2026-11-15. Two later merged commits are
carried by 0010: `0bc4a591d152` moves the budgeted DTIM decision to TX, and
`ff4d3699bf38` applies that decision to SDIO. In AP mode, multicast frames
could otherwise retain the TX pages required by unicast traffic and DHCP.
The backport preserves the upstream protocol, DTIM and budget checks. It
includes the common TX helper, its state/init and the SDIO call; the USB
relocation is omitted because the QM1 combined module builds SDIO only.
This corrects a source-level issue; AP traffic on QM1 has not been tested.


## Firmware recovery CAM cleanup

Patch 0022 clears the occupied hardware key slots under the device mutex
that serializes key changes. The previous recovery callback wrote SDIO
registers in an RCU read-side section, where claiming the SDIO host may
sleep. The driver already tracks installed slots in `sec.cam_map`, so the
cleanup can use slot indexes directly. The LPS-triggered recovery remains
restricted to PCIe.

## SDIO RX request bounds

Patch 0023 rejects requests exceeding the chip RX FIFO before size
alignment, allocation and port I/O. The RTL8723B limit is 16384 bytes.
This check is independent of the advertised HT A-MPDU length and the
per-frame bounds in 0014. It does not reset the device on a bad read.

## SDIO RX split failure and status sampling

On RTL8723BS, patch 0024 makes one smaller allocation attempt per failed
split when the remaining bytes fit in less space than the current entry.
The original buffer goes to the current frame. The independent copy of
the tail passes through the same descriptor checks as a normal split.

Patch 0025 uses debug mask 0x00100000 even when CONFIG_RTW88_DEBUG is off.
Each existing HT counter read (0xf90) reports hardware OK/error fields
for the current sampling window. These include HT traffic across TIDs.
The cumulative HISR samples can count a latched bit repeatedly. Read
errors include failed 32-bit reads and all-ones HISR responses while
logging is enabled. The cumulative tail_saved and tail_lost count split
failures with and without a successful tail copy, even with debug off.
They cannot measure the number of frames delivered or lost.

The host C test extracts the two patched functions and mocks the allocator,
descriptor decoder, SDIO and handoff. It runs from test-upstream-patches.sh.
For sanitizers run bash scripts/test-rtw88-rx-tail.sh DIR -fsanitize=address,undefined
on patched sources. Add -DBASELINE for a tree ending at patch 0023.

## RTL8723BS stop and restart

Patch 0026 disables deferred firmware event work outside the device mutex.
After power_off has synchronized the SDIO IRQ and stopped the TX handler,
it discards queued C2H messages, synchronizes the TX report timer and
returns pending report frames through the existing mac80211 purge path.
The worker is re-enabled before leaving stop. This only affects 8723BS.
It neither initiates a restart nor detects firmware stalls.

The stop test extracts rtw_core_stop from the patched tree. Its 256
schedules cover presence or absence of a deferred event and a pending
report at four boundaries, assuming no consumer runs before cancellation.
This deterministic model checks state isolation, not real-time failure
rates or hardware recovery. Run scripts/test-rtw88-stop.sh DIR -DBASELINE
against the source through patch 0025 to reproduce leftover state.

## RTL8723BS TX completion and write errors

Patch 0027 retains the full descriptor and alignment prefix length in
SDIO TX bookkeeping. On completion or discard, mac80211 receives a frame
starting at its original header. The gap is zeroed before submission.

Patch 0028 keeps delayed retry for -EBUSY and -ENOMEM. Other write
errors retire the affected frame once, check the wake watermark and
defer a remaining backlog. This prevents up to 1000 immediate attempts
on a single frame. A failed write can still lose that frame.

The host TX test exercises all eight alignments, completion, purge,
transient retry and a persistent I/O failure. Run scripts/test-rtw88-tx.sh
DIR -DBASELINE against sources through 0026 to reproduce the old loop.

## The vendor fallback tree does not have these

`patches/rtw88/` holds the patches for the *vendor* tree, which is only
used when the upstream tree cannot be built.  That tree carries the TX
report purge timeout fix but **not** the fixes above — it is a fallback,
not the shipping path. The publishing workflow now fails if the upstream
build fails; it cannot silently publish a staging fallback image.

## Verification

`scripts/test-upstream-patches.sh` is the blocking check (it runs in the
`lint` workflow).  It

1. rejects any patch whose diff header carries the kernel-tree prefix,
2. fetches the pinned upstream files (`mac80211.c`, `rtw8723bs.c`, `tx.c`,
   `sdio.c`, `rtw8723b.c`, `ps.c`) at the pinned SHA,
3. applies the whole series **in order** with GNU patch (`-p1`), and
4. checks the result for the expected content: the oversized-RX guard,
   the RX status copy *after* the frequency update, no `channel_invalid`,
   `nss = 1`, `ant_num = 1` and `bw = BIT(RTW_CHANNEL_WIDTH_20)` only,
   the firmware recovery call on the LPS-leave failure path, the raw RX
   SNR, and the CAM allocation sitting inside `case SET_KEY:`.

This check exists because the alternative failure mode is quiet: when a
patch does not apply, `scripts/build-rtw88-8723bs-module.sh` falls back to
the vendor tree, the build does not fail, and the only symptom is an
image that ships the staging driver with its known permanent-hang paths.

Compilation, symbol CRC checks and effective SDIO autoload/dependency
resolution are covered by CI. They do not prove module probe or traffic
on the physical controller; that requires device evidence.

## RTL8723BS interrupt acknowledgements and voice traffic

Patch 0029 skips empty HISR acknowledgements. The RX request remains
hardware-cleared. Nonzero status and other chips keep the existing path.

Patch 0030 moves VO to the high SDIO port and high free-page pool on
8723BS, matching the SDIO row in rqpn_table_8723b and Realtek's normal
three-pipe mapping. The port test compares all eight queues and both
chip paths, including address rounding. The management port is unchanged.

Patch 0031 routes 8723BS management frames to HIGH, matching the
existing page accounting and three-pipe hardware mapping. Other chips
keep EXTRA. The management descriptor QSEL stays unchanged.

Patch 0032 uses an aligned 32-bit read for the RX request on powered
8723BS only. Only the low 16 bits are the length. The upper half holds
OQT credits. See Realtek's [RX DMA drain](https://github.com/ap17/rtl8723bs/blob/8171031d9dd3d795b73b3fcfc296b810aa791d31/hal/rtl8723b/sdio/sdio_ops.c#L1647-L1652).
The test exercises the actual ISR with mocked register and FIFO calls.

### Scan PM nulls (0042)

The SDIO worker can still be sending the 8723BS station's PM=1 null
when mac80211 retunes for a software scan. The normal flush releases
the device mutex before a single 4–5 ms yield for that pending frame.
This does not infer acknowledgement, replay a frame, change the scan
schedule or turn off 20/40 MHz coexistence. Completed scans may take
longer. The guard has no effect outside the targeted scan path.

Set `scan_pm_guard=0` on the module to opt out. A root write of
`N` to `/sys/module/rtw88_qm1/parameters/scan_pm_guard` applies from
the next software scan without persisting any change. This disables
the guard; it does not replace the currently loaded module.

### Archived TX credit experiments (not in the module)

The three patch files below are under `experiments/`. Only the host
self-test applies them to a separate temporary tree. The built SDIO
path uses the 0034 baseline, with no extra credit sleeps or knobs.

Patch 0035 rechecks data page credits once after 200–400 µs when
8723BS runs short before a write. If still busy, the existing delayed
work retry applies. The delay is experimental. The [vendor driver](https://github.com/ap17/rtl8723bs/blob/8171031d9dd3d795b73b3fcfc296b810aa791d31/hal/rtl8723b/sdio/rtl8723bs_xmit.c#L86-L114)
also refreshes credits before deferring. Test the pre-write check
separately from OQT starvation and errors returned by bus writes.

Patch 0039 lets synchronous firmware writes run during the single
pre-write data-credit sleep. No page or OQT slot has been consumed.
The data worker checks again under the mutex; no write is replayed.
The root-only credit_wait_us parameter sets the lower bound of that
sleep, with 200 us of slack. The default and out-of-range fallback
are 200 us; the upper setting is 1200 us. It is not a busy loop.

Patch 0040 adds an opt-in retry_before_tick comparison at the default
200 us setting only. After a second page shortage on BE, an already
pending kick is left alone. Otherwise the single TX worker sleeps once
for 800–1000 us outside the host and mutex. Stop or a fresh kick skips
the extra read. A continued shortage still uses delayed work. OQT and
port errors are never retried by this check.
