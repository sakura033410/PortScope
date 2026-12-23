# PortScope · Windows 串口调试工具

**[下载 PortScope.exe · v2.0.0 正式版 · Windows x64](https://github.com/sakura033410/PortScope/releases/download/v2.0.0/PortScope.exe)** · [发布说明](https://github.com/sakura033410/PortScope/releases/tag/v2.0.0)

PortScope 可以同时调试多个串口，对照查看 HEX 和文本，绘制实时波形，解析 Modbus RTU、AT 和自定义协议。使用 C++、Win32、Direct2D 和 DirectWrite 开发，串口采用 Windows 异步 I/O。

下载后直接双击 `PortScope.exe`，无需安装 Python、Qt 或额外的 C++ 运行库。启动时串口保持关闭，不自动恢复发送任务。

## 界面预览

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/monitor-dark.png">
  <img src="docs/monitor-light.png" alt="PortScope 收发监视：在 LOOP 虚拟回环中对照查看 TX 和 RX 的十六进制数据与 UTF-8 文本">
</picture>

<details>
<summary>查看 Modbus RTU 协议解析界面</summary>

选中响应帧后，右侧显示 CRC 校验结果和寄存器值。图中两个保持寄存器的值分别为 1 和 258。

![Modbus RTU 读保持寄存器示例：请求帧、响应帧和 CRC16 校验结果](docs/modbus-rtu.png)

</details>

## 窗口与布局

关闭时自动记住显示器、窗口位置、大小和最大化状态。最大化时关闭，下次仍最大化，点「还原」可回到原来的尺寸和位置。若原显示器已拔掉，窗口会移到主屏幕。最小化时退出，下次会直接显示窗口。

- **窗口置顶**：点击标题栏图钉让助手保持在其他窗口上方，再点一次取消。重启后保留设置。
- **恢复默认布局**：打开右上角的「显示设置」，点击「恢复默认布局」。窗口回到当前屏幕中央，左栏、发送区、对照列宽和行距恢复默认，不改变主题、置顶、连接状态或快捷指令。

## 不接硬件，先用 LOOP 测试

1. 选择 **LOOP · 虚拟回环**，点击 **打开串口**。按 **F1** 填入第一条共享指令，或自行输入 `Hello, world!`，按 **Ctrl + Enter**。应看到 TX 和内容相同的 RX。点击指令右侧的纸飞机会直接发送。
2. 清空输入，选 **HEX** 和 **无换行**，输入 `01 03 00 00 00 02`，校验选 **CRC16**。预览应追加 `C4 0B`，共 8 字节。发送后选中 RX，再点 **填入发送区**，可复用原始字节，不会重复加行尾和校验。
3. 清空输入再切换至 **文本**，校验选 **无**、行尾选 **CRLF**，输入 `1,2,3`。设定 500 ms，勾选 **定时发送**，进入 **数据波形**，可见三个通道。点 **停止发送** 结束任务。回环只回送原文，不会模拟协议从站。

## 接入设备

- 用顶部 **＋** 或端口下拉框选择实际 COM 口。确认参数、流控、RTS 和 DTR 后再打开。关闭串口后可改通信参数。多个端口可以同时打开，切换标签不会停止原端口正在执行的任务。
- **断线自动重连** 只在原端口和设备标识匹配时生效。断线停止发送任务，恢复连接后需手动重启。无法确认身份时请重新选择端口。
- **收发监视** 显示串口读写块，一个块不一定是一帧。按 **Ctrl + F** 搜索，按 **Esc** 退出搜索。可连续滚动查阅缓存，暂停显示不停止接收。长数据在各列内自动换行，HEX 按整字节换行。显示换行不会插入 CR、LF，也不影响复制和导出。
- **调整布局**：拖动左栏右侧的竖条调整宽度，拖动发送区上沿的横条调整高度。在「对照」模式下，还可以拖动表头「十六进制」与「文本」之间的双竖线调整列宽。所有串口共用这三项设置，重启后保留。双击任意手柄可单独恢复该项默认值。
- **切换主题**：点窗口右上角的月亮或太阳，也可在「显示设置」里选择浅色或深色。收发区、波形、协议页、工具箱和弹窗同步切换。
- **数据波形** 支持分隔符文本、FireWater、JustFloat 和自定义二进制。可选 RX 或 TX、设置名称与单位，最多 32 通道，保留最近 20,000 点。滚轮缩放、拖动平移、单击锁定游标。
- **协议解析** 默认显示原始字节；可选自定义字段、Modbus RTU 或 AT。按需设置超时、固定长度、分隔符或帧头帧尾。Modbus 查询生成器只填入发送区，不直接发送。
- **快捷指令** 和 **多条发送** 共用一份列表。新增或切换串口不会改变列表；编辑、排序、勾选和导入对所有串口生效。点击发送只发往当前串口。首次升级时会合并各端口的自定义指令，同一条指令仅间隔或勾选状态不同时不重复添加。
- **多条发送** 支持导入和导出 JSON。每行间隔是该行发送后的等待时间；循环次数 0 表示连续发送。**文件发送** 可按原始字节、按行或 XMODEM 发送。使用 XMODEM 时先让接收端进入接收状态。
- **日志**：点击收发区右上角下载图标可导出 TXT、CSV、BIN 或开启连续记录。缓存上限为 20,000 条或 8 MiB，长时间采集请提前开启连续记录。连续记录写入时间、方向与 HEX。
- **工具箱** 提供字节查看、大小端与浮点数解读、校验计算、文本与 HEX 转换、指令与日志管理。

## 本地配置与升级

各串口独立保存端口参数、输入草稿和最近发送历史。这些内容与共享快捷指令、显示设置一起保存在 `%LOCALAPPDATA%\PortScope\sessions.json`，窗口位置和大小保存在同目录的 `window.json`。接收数据默认不写入磁盘。软件仅在本地运行。

从 1.0.5 升级时，程序自动读取已有配置，保留波形和协议设置，并在同目录保留一份 `sessions.pre-native.json`。读取配置失败时以只读方式启动，不覆盖原文件。若要恢复升级前的指令或草稿，请先退出程序，备份当前 `sessions.json`，再用 `sessions.pre-native.json` 的副本替换它。

## 构建与离线检查

在 Windows x64 上使用支持 C++20 和 POSIX 线程的 MinGW-w64，确保 `g++`、`windres`、`mingw32-make` 位于 PATH。打开项目根目录下的 PowerShell，执行：

```powershell
.\build.ps1
```

成品为 `dist\PortScope.exe`，中间文件存放在 `build\`。运行以下命令，在独立的空目录中进行 LOOP 自测：

```powershell
$out = Join-Path $env:TEMP ('PortScope-' + [guid]::NewGuid().ToString('N'))
$p = Start-Process .\dist\PortScope.exe -ArgumentList ('--self-test "' + $out + '"') -WindowStyle Hidden -Wait -PassThru
Get-Content -Encoding UTF8 (Join-Path $out 'result.json')
if ($p.ExitCode) { throw "自测失败：$($p.ExitCode)" }
```

自测只允许打开 LOOP，配置、日志和截图均写入测试目录。回环不替代实体串口的断线重连、控制线和 XMODEM 握手测试。串口模拟、配置迁移、波形、协议的独立回归测试见 [tests](tests/)，编译命令在对应文件开头。

## 第三方组件

图标来自 [Lucide](vendor/lucide-LICENSE.txt)，JSON 解析使用 [nlohmann/json](vendor/json-LICENSE.txt)。许可已嵌入 EXE，可从「显示设置 → 开源许可」查看。
