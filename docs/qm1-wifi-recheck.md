# QM1：同一网络多接入点时，一次性复核弱连接

适用于 Debian Installer 安装、内置 RTL8723BS、rtw88_qm1 及 ifupdown
管理的 wlan0。这个工具不重装驱动、不接管联网、不启动后台扫描，也不会
写入无线配置、修改密码或永久锁定 BSSID。它只帮助纠正重新关联后选到的
较弱接入点，不能消除空口丢包。仅用于已信任、由自己管理的网络。

## 安装及使用

从本仓库根目录执行。安装前先检查目标路径没有同名自定义文件：

```sh
python3 -B scripts/test-qm1-wifi-recheck.py
sudo install -o root -g root -m 0755 scripts/qm1-wifi-recheck.py /usr/local/sbin/qm1-wifi-recheck
```

1. **每次开机后，先确认已在预期的强接入点，且双栈可用**。执行
   `sudo qm1-wifi-recheck --remember`，把这个已认证的接入点记作本次开机的
   参考。仅在受保护的 /run 目录存放接入点地址和网络特征摘要，不记录口令。
   没有可信参考时不自动选新接入点。
2. `sudo qm1-wifi-recheck` 默认只看当前关联和现有缓存，不发起扫描或切换。
   缓存过期不代表接入点不可用。
3. 发现重连后速度突然下降时，暂停流量，再执行一次：

```sh
sudo systemd-run --quiet --wait --collect --unit=qm1-wifi-check /usr/local/sbin/qm1-wifi-recheck --apply
sudo journalctl -u qm1-wifi-check --no-pager -n 8
```

使用独立的临时 systemd 单元，SSH 暂断不会终止工作。操作可能触发重新认证
和 DHCP，网络会短时中断。不要在远程关键作业中运行。没有跨重启的定时器、
常驻进程或 if-up 自动钩子。取消使用时，先确认没有恢复任务，再移除脚本；
/run 下的参考记录会在重启时消失。

## 保护范围

- 仅单一、未固定 BSSID 的 WPA2-PSK/CCMP 配置，2.4 GHz、同一 SSID、
  频率与匹配的安全标记。不替代 WPA3、企业认证、漫游管理或多网络策略。
  依赖 wpa_cli、ifupdown 的 PID 文件、systemd、Python 3、iproute2 和
  iputils-ping。要求两端默认网关均可响应相应协议的 ICMP。
- 当前平均信号须不高于 −58 dBm。总流量达到 64 KiB/s 时放弃本次动作。
  最多请求四次同频扫描，连续两次都获得新鲜数据，目标至少 −55 dBm，
  比当前平均信号高至少 15 dB，且扫描值差至少 12 dB 才显式切换。
  如果 supplicant 已经自行切换，工具只核验，不重复切换。
- 第一次主动扫描前就启动独立的 65 秒恢复保护，切换后复核原参考身份及
  IPv4/IPv6 网关两次。目标未恢复时，在原网络和策略仍可信的条件下尝试
  退回先前的接入点；如果用户已改变网络、禁用连接、supplicant 被重启或
  接入点消失，则不盲目连接。保护并非带外通道，不保证所有故障都能自救。
  复核失败可在本地检查 `systemctl list-timers 'qm1-wifi-return-*'`。
- 同机有互斥锁及 5 分钟退避。已在参考接入点或复核成功返回 0；
  不满足安全前提时通常返回 2 并说明原因。当前版本不默认启用任何动作。
