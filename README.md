# foo_input_atrac — foobar2000 ATRAC3 / ATRAC3plus OMA 输入插件

本仓库是独立的 foobar2000 x64 组件工程，只负责 foobar2000 集成，不包含
ATRAC3/ATRAC3plus 编解码器，也不修改或重分发 `atrac_coder_rs` 的源码。

> ## 必须配合 atrac_coder_rs Release 使用
>
> 本组件依赖 [`atrac_coder_rs`](https://github.com/miemiekurisu/atrac_coder_rs)
> 项目的 `atrac3.exe`。当前验证版本：**atrac3 2.1.0 (x86_64 Windows)**。
>
> - Release：https://github.com/miemiekurisu/atrac_coder_rs/releases/tag/v2.1.0
> - 资产：`atrac3-2.1.0-x86_64-pc-windows-msvc.exe`
>
> 将下载的 exe 重命名为 `atrac3.exe`，放到 `foobar2000.exe` 同目录；或设置
> 环境变量 `ATRAC3_EXE` 指向该 exe 的完整路径。没有 `atrac3.exe` 时，
> 插件可以注册文件类型并读取标签，但无法播放或解码。

## 解决什么问题

foobar2000 原生不认识 ATRAC3 / ATRAC3plus 的 OMA/EA3 容器，因此即使
`atrac3.exe` 能编码、解码，foobar2000 也无法直接把 `.oma` 文件加入播放列表、
读取标签或显示封面。本组件向 foobar2000 注册：

- 输入解码器（`.oma`、`.ea3`、`.oma3`、`.at3`、`.aa3`）
- EA3/ID3v2.3 标签读写器
- 内嵌封面读取器与编辑器（APIC）

这样 foobar2000 就能播放、转换、编辑标签和传输封面。

## 功能

- 播放 ATRAC3 LP2/LP4 与 ATRAC3plus OMA；解码由外部 `atrac3.exe` 通过管道
  输出 raw PCM，插件再交给 foobar2000。
- 快速前跳：复用当前解码进程，从管道丢弃目标位置之前的 PCM。
- 后跳/从中间开始播放：重新启动解码进程并从文件头跳到目标位置。
- 读到文件结尾或 seek 超出结尾时干净停止，不残留解码进程。
- 读取 EA3/ID3v2.3 文本帧（UTF-16BE/UTF-8/Latin-1，中文标签可用）。
- 写入文本标签，音频载荷逐字节保持不变。
- 读取/替换/删除封面；支持 front/back/disc/icon/artist，转换器传输的前封面
  会写为 `APIC` kind=3。
- Converter 转换时可直接把源文件的标签与内嵌封面写进输出 OMA。
- `TOTALTRACKS`/`TRACKTOTAL` 与 `TOTALDISCS`/`DISCTOTAL` 会折叠进标准
  `TRCK`、`TPOS`（例如 `15/15`、`1/3`），不再重复写 `TXXX`。

## 安装

### 1. 安装 atrac_coder_rs Release

从 [`atrac_coder_rs` v2.1.0 Release](https://github.com/miemiekurisu/atrac_coder_rs/releases/tag/v2.1.0)
下载 Windows x64 资产 `atrac3-2.1.0-x86_64-pc-windows-msvc.exe`，然后任选一种：

- 重命名为 `atrac3.exe`，放到 `foobar2000.exe` 同目录；
- 设置环境变量 `ATRAC3_EXE` 指向该 exe 的完整路径。

插件还会在自身目录、`foobar2000.exe` 目录的上级目录、当前目录和 `PATH`
中查找 `atrac3.exe`。

### 2. 安装本组件

发行包：`release/foo_input_atrac-0.1.0.fb2k-component`

- 双击 `.fb2k-component`，按 foobar2000 提示安装；
- 或打开 **Preferences → Components → Install**，选择该文件；
- 安装后重启 foobar2000。

也可以手动复制 `foo_input_atrac.dll` 到：

```
<foobar2000 profile>\user-components-x64\foo_input_atrac\foo_input_atrac.dll
```

组件文件名固定为 `foo_input_atrac.dll`，组件 GUID 为
`{7F8F4A2E-3B64-4F5D-9A1C-2D3E4F506172}`。只支持 x64 foobar2000 2.x。

`.fb2k-component` 包内只有 `foo_input_atrac.dll`，不包含 `atrac3.exe`、
测试音频或封面图片。

## 目录结构

```
foo_input_atrac/
  Directory.Build.props       SDK 路径配置
  foo_input_atrac.vcxproj     主插件工程（x64）
  build.ps1                   构建脚本
  package_release.ps1         生成 .fb2k-component 发行包
  src/
    main.cpp                  组件注册、文件类型声明
    input_atrac.*             input 解码器 + 标签读写
    album_art_atrac.*         APIC 封面读取/编辑
    ea3.*                     EA3 容器与 ID3v2.3 帧解析/序列化
    decoder_process.*         atrac3.exe 子进程与 PCM 管道
    foobar_common.*           公共工具
  tests/test_ea3.cpp          EA3 解析/重写回归测试源码
  release/
    foo_input_atrac-0.1.0.fb2k-component
    foo_input_atrac-0.1.0.fb2k-component.sha256
  README.md
```

## 构建

环境：Windows x64、Visual Studio 2026（工具集 `v145`）、foobar2000 SDK。

`Directory.Build.props` 默认把 SDK 放在工程上级目录的
`work/foo-sdk-2026-12-03`。如果 SDK 在其他位置，用 `-SdkDir` 指定：

```powershell
.\build.ps1 -SdkDir 'C:\path\to\foo-sdk'
```

也可以直接调用 MSBuild：

```powershell
$msbuild = 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe'
& $msbuild '.\foo_input_atrac.vcxproj' `
  /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v145 `
  "/p:FooSdkDir=C:\path\to\foo-sdk" /m
```

构建产物：`build/Release/foo_input_atrac.dll`。

生成可安装发行包：

```powershell
.\package_release.ps1
```

脚本会从 `src/main.cpp` 读取组件版本号，构建 Release DLL，并生成
`release/foo_input_atrac-<version>.fb2k-component` 与对应的 `.sha256`。

`tests/test_ea3.cpp` 是 EA3 解析/重写回归测试源码；运行它需要一个本地 OMA
样本。本仓库不包含任何测试音频。

## Converter：标签与封面传输

在 foobar2000 中新建/编辑 Converter 预设：

- 输出格式：`Command-Line Encoder`
- Encoder：`atrac3.exe`
- Extension：`oma`
- Parameters：
  - LP2：`--lp2 -q --stdin -o %d`
  - LP4：`--lp4 -q --stdin -o %d`
  - ATRAC3plus 352 kbps：`--minimal-header --plus 352 -q --stdin -o %d`
- Destination：输出目录与文件名模式（例如 `%filename%` 或
  `%tracknumber%-%title%`）
- Processing：
  - 勾选 **Transfer tags**
  - 勾选 **Transfer attached pictures**
  - 建议勾选 **Verify output / decode postprocess**（转换后完整解码一遍）

标签映射：

- `TITLE → TIT2`、`ARTIST → TPE1`、`ALBUM → TALB`、`DATE → TYER`、
  `GENRE → TCON`、`tracknumber → TRCK`、`discnumber → TPOS`、
  `album artist → TPE2`、`comment → COMM`。
- `TOTALTRACKS`/`TRACKTOTAL` 与 `TOTALDISCS`/`DISCTOTAL` 会折叠进
  `TRCK`、`TPOS`；其余未知字段仍按原名写入 `TXXX`，例如 `PERFORMER`。
- 内嵌封面写为 `APIC`（front cover 为 kind=3），字节与源封面一致。

注意：foobar2000 的 `/context_command:"<preset>"` 命令行接口不能直接调用
Converter 预设（这是 foobar2000 命令行的限制，不是插件缺陷）。请使用
右键菜单 **Convert → <preset>**，或 `/context_command:"Quick convert"` 打开
Quick Convert 对话框。

## 验证摘要

- `tests/test_ea3.cpp` 解析/重写回归测试 `PASS`。
- LP2 与 ATRAC3plus 352 kbps 转换输出均可完整解码，exit 0，100%。
- 两种输出均保留 `TIT2/TPE1/TALB/TYER/TCON/TRCK/TPOS/TPE2`、`TXXX PERFORMER`
  和 `APIC` 前封面；`TRCK=15/15`、`TPOS=1/3`。
- 前封面为 277453 字节 JPEG，SHA256 与源封面一致。
- 前跳复用同一解码进程；后跳重启进程后位置正确；越过结尾自动停止。
- 修改/删除标签与封面后，`atrac3 --compare` 显示音频载荷逐字节一致。
- x64 foobar2000 2.26.2 实测无新增崩溃报告。

验证使用的音频与图片素材均在仓库之外，本仓库不提交任何版权音频。

## 已知限制

- 仅提供 x64 构建；32 位 foobar2000 需要自行用 x86 SDK 重编。
- 必须依赖外部 `atrac3.exe`；每个音轨启动一个解码进程。后跳需要从文件头
  重新解码到目标位置，长文件后跳会比前跳慢。
- 标签编辑会重写整个 OMA 文件；播放中编辑可能因文件被解码进程占用而失败，
  建议先停止播放或使用 foobar2000 的正常提示流程。
- 官方 `foo_input_validator`（Decoder Validator）目前只有 x86 版本，无法在
  x64 foobar2000 中加载；本项目用实际播放、seek、标签读写和 `--compare`
  做了等价验证。

## Release 与依赖

- 本组件 Release：https://github.com/miemiekurisu/foobar2000_atrac_plugin/releases/tag/v0.1.0
- 可安装包：`release/foo_input_atrac-0.1.0.fb2k-component`
- SHA256：`a8d27e38e2f4129bbee75da9faacdba3ff4c6d7d7a07a3cf3d01784ee80a8f1c`
- 必须配合的编解码器 Release：
  https://github.com/miemiekurisu/atrac_coder_rs/releases/tag/v2.1.0

## 参考资料

- foobar2000 SDK：https://foobar2000.org/?page=SDK
- SDK 在线文档：https://topia.github.io/foobar2000-sdk/SDK/sdk-readme.html
- Input decoder / 标签与封面子系统说明：
  https://deepwiki.com/reupen/foobar2000-sdk-unmodified/4.2-input-decoders-and-packet-decoding
  https://deepwiki.com/reupen/foobar2000-sdk-unmodified/5.3-tagging-cuesheets-and-album-art
- 最小插件示例：https://github.com/Chocobo1/fb2k_example
- foobar2000 命令行指南：https://wiki.hydrogenaud.io/index.php?title=Foobar2000:Commandline_Guide
- atrac_coder_rs：https://github.com/miemiekurisu/atrac_coder_rs
