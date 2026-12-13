# QM1 Wi-Fi：每个内核保留自己的驱动

只适用于 Debian 13 amd64，ABI 形如 `6.12.117+deb13-amd64`。从成功的
`build-wifi-module` 运行下载 **qm1-rtw88-abi-packages**，先核对运行来自
本仓库 main，再在解压目录执行 `sha256sum -c SHA256SUMS`。下载中的两个
内核版本用于验证并存，不表示要切换内核。保持当前能联网的内核和驱动。

| 包 | 用途 |
| --- | --- |
| `qm1-rtw88-8723bs-common` | 全新安装的共享固件和 modprobe 策略，无内核模块；由 SDIO 别名自动加载。 |
| `qm1-rtw88-8723bs-modules-<ABI>` | 推荐。每个 ABI 独立包，只安装这一版内核的模块，依赖匹配的内核包。 |
| `qm1-rtw88-8723bs-dkms` | 可选。安装已打好相同补丁的源码，在本机已有或将来安装的受支持内核头上构建。不下载源码。 |

## 用法及迁移

- **已装旧包** `qm1-rtw88-8723bs`：保留它（以及对应旧内核）。旧包已提供
  固件与配置，**不要**另装 common，也不要用另一个 ABI 的旧格式同名
  .deb 覆盖它。在已有新内核且有恢复手段时，只选择新 ABI 的 modules 包。
  若只有当前这一版且已有工作模块，则不必做任何迁移。
- **全新安装**：在无旧包的系统中将 common 与该内核的 modules 包一起交给
  apt。无需先装旧包。不要安装目录中所有 .deb，也不要混用旧版构建产物。
- 示例（先用目标系统的实际值替换 ABI，先模拟，确认不删除现用内核或驱动）：

```sh
abi='6.12.117+deb13-amd64'
dpkg-query -W "linux-image-$abi"
# 已装旧包的系统：只模拟加装一个尚无驱动的新 ABI
apt-get -s install ./qm1-rtw88-8723bs-modules-${abi}_*_amd64.deb
# 全新系统：改用下面一行
apt-get -s install ./qm1-rtw88-8723bs-common_*_amd64.deb ./qm1-rtw88-8723bs-modules-${abi}_*_amd64.deb
```

确认计划后，仅对选定的一行用 sudo 执行并移除 `-s`。脚本不切换当前
模块或启动项。检查 `modinfo -k "$abi" -n rtw88_qm1` 和
`modprobe -S "$abi" -b --show-depends sdio:c00v024CdB723`，应只有一份
QM1 驱动。核对 vermagic、磁盘空间、模块签名和可用的旧内核后再考虑重启。
内核包本身的 Debian 安装钩子可能更新启动菜单；本方案不替用户选默认项。

## 可选 DKMS

同时需要目标 ABI 的 `linux-headers-<ABI>`；仅安装内核镜像不足以构建。
未装旧包时仍需要 common。DKMS 使用 Debian 的 header hook，首次安装时
检查已有的受支持头文件，编译并发限制为 2。未匹配的内核、无头文件、
签名未信任、空间不足或编译失败都不能视为新内核可以启动联网。
用 `dkms status` 及上面的 modinfo、modprobe 只读命令逐内核核验。

预编译驱动已存在时 DKMS 跳过对应 ABI。即使 DKMS 构建缓存先于预编译包，
其安装前也会再检查，避免 DKMS 把工作模块移走。反向操作时预编译包拒绝
覆盖 DKMS、v1 或未受管的同名模块。不要用强制选项或并行执行两套安装。
不提供自动接管或替换已工作的同 ABI 驱动。移除模块包只影响它自己的
ABI；移除 DKMS 会移除由它管理的各 ABI 模块。不要移除当前唯一可用驱动。
旧式 v1 包无这些防护，混用不在保障范围内。

## 构建边界

继续使用原工作流的 upstream-full 入口，固定上游 05441d697、33 个生效
补丁和 #43 的 101 份 C/头文件摘要；DKMS 复用同一 Kbuild 和符号 CRC 校验。
不同 ABI 或构建路径的模块哈希不必相同。CI 在一次性 Debian 容器使用真实
内核、dpkg 和 DKMS 做双 ABI、旧版保留、双向冲突及卸载回归，不加载模块。
这不替代实机启动、硬件联网或 Secure Boot 验证。此处不改 Debian 安装
ISO、现有设备、系统 mac80211 或 GRUB。
