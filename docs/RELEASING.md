# 发版流程

一次发版从改代码到 Fab 上架。前五步在本地完成；推送 main 之后，打包和 GitHub Release 由 [`.github/workflows/release.yml`](../.github/workflows/release.yml) 自动完成；最后一步 Fab 只能人工操作。

## 步骤

1. **提交修复**。修 issue 的提交说明里写 `Fixes #N`，推送到 main 后 GitHub 会自动关闭该 issue。
   完成标准：每个要关闭的 issue 都至少被一个提交的 `Fixes #N` 引用。

2. **编译全部引擎版本**。运行 `.\BuildAllEngines.ps1`，它会按注册表找到本机安装的 UE 5.1–5.9，逐个执行 `RunUAT BuildPlugin`。只想快速验证时，可以先跑最老和最新的版本：`-Versions 5.1,5.9`。
   完成标准：9 个版本都输出 `OK`，脚本以 0 退出。Fab 会在服务器上重新编译，任何一个版本编不过都会被退回。

3. **升版本号**。在 [`LanguageOne/LanguageOne.uplugin`](../LanguageOne/LanguageOne.uplugin) 里把 `Version`（整数）加 1，并把 `VersionName` 改成新版本号，比如 `"1.7"`。
   完成标准：`Version` 比上一个 tag 的大，`VersionName` 对应的 tag `vX.Y` 还不存在。CI 会检查这两条。

4. **写更新记录**。两份使用说明都要在"版本历史"最上面加一个新小节：
   - [`docs/翻译功能使用说明.md`](翻译功能使用说明.md)：`### vX.Y (当前)`
   - [`docs/TRANSLATION_GUIDE.md`](TRANSLATION_GUIDE.md)：`### vX.Y (Current)`

   同时去掉上一版标题上的 `(当前)` / `(Current)`。这两个小节就是 Release 的发布说明，中文在上、英文在下。
   完成标准：两份文件都有 `### vX.Y ` 开头的标题，且下面有内容。缺任何一份，CI 都会拒绝发布；本地运行 `Package.ps1` 也会给出警告。

5. **推送 main**。推送后 `release.yml` 会读取 `VersionName`、检查第 3、4 步、运行 `Package.ps1` 打出 9 个 zip，然后创建 Release `vX.Y` 并上传。
   完成标准：`gh release view vX.Y` 显示 9 个 `0N_LanguageOne_UE5.N.zip` 附件，且该 Release 是 Latest。

6. **更新 Fab**。在 Fab 后台把已有引擎版本的"版本标题"改成 `vX.Y`，填写版本更新说明，然后提交审核。文件链接不用改。后台出现 5.9 之后，再补 `09_LanguageOne_UE5.9.zip`。
   完成标准：后台里列出的每个引擎版本都已提交，进入审核或已通过。

## 日常开发和排查

```powershell
.\Dev.ps1 link  -Project D:\Proj\Proj.uproject   # 一次：把插件链接进项目的 Plugins（不复制，改这里项目里即生效）
.\Dev.ps1 build                                  # 编译项目的编辑器（-Project 首次用过后会记住）
.\Dev.ps1 open                                   # 启动编辑器
.\Dev.ps1 log                                    # 打印上次编辑器日志里和插件有关的行、报错
.\Package.ps1 -Versions 5.9                      # 只打某几个版本的包，结尾自动预检
python Tools/preflight.py --zips Packages/Release   # 单独预检
```

`Dev.ps1` 只做过语法检查，没在 Windows 上实跑过；第一次用如果报错，把输出贴出来改。`Package.ps1` 和预检在 Linux 的 pwsh 下实跑过，产物和线上 v1.7 的 zip 逐文件比对一致（只多一个 `Content/` 目录）。

## Fab 改为上传压缩包之后

Fab 现在的代码插件是直接上传 `.zip`，由 Fab 按勾选的引擎版本自动编译。官方文档《Asset File Format and Structure Requirements in Fab》的 Unreal Engine Code Plugins 一节（2026-12 查阅）要求：

| 要求 | 这里怎么满足 |
|:---|:---|
| 一个 zip 只含一个插件，不加密 | 每个 zip 里只有一个 `LanguageOne/` 文件夹 |
| 必须包含 `.uplugin`、`Source`、`Content`、`Config` | 插件没有内容资产，`Package.ps1` 打包时补一个空的 `Content/`；预检会查这四项 |
| 编译失败会退回草稿并给出日志 | 发版前 `BuildAllEngines.ps1` 全过 |

上传方式：第 6 步改为在 Fab 后台每个引擎版本下上传对应的 `0N_LanguageOne_UE5.N.zip`（从 Release 页面下载，或本地 `Package.ps1` 打）。已经用链接上架的版本，如果后台还允许沿用链接，可以不动。

**待确认**：同一份代码是否只传一个不带 `EngineVersion` 的 zip 就能让 Fab 编所有版本；老的链接方式什么时候停用。在后台实际操作一次后把结论记到这里。

预检另外会提示（不算失败）：3 个源文件首行不是版权声明（`LanguageOneSettings.cpp`、`LanguageOneStyle.cpp`、`LanguageOneCompatibility.h`），其余文件的版权行写的是 `Copyright Epic Games, Inc.`（模板自带的）。老商城审核要求每个源文件首行是发布者自己的版权声明，要不要统一改成自己的由作者决定。

## 为什么这样设计

- **zip 文件名不带版本号**（`01_LanguageOne_UE5.1.zip` … `09_LanguageOne_UE5.9.zip`）。Fab 上填的是 `https://github.com/AniBullet/language-one/releases/latest/download/<文件名>`，永远指向标记为 Latest 的 Release。所以改文件名会让 Fab 链接 404，Release 也不能标成 pre-release 或 draft。
- **推送 main 就会发版，但只发一次**。tag 已存在时工作流直接跳过，所以平时推送不会重复发布。要重新发布同一个版本的内容，就升一个新版本号，不要删 tag 重发。
- **Fab 可能在审核时就把 zip 拉走存一份**。所以新的 Release 发出后，还要在 Fab 里提交更新，用户拿到的才是新包。
- **`Package.ps1` 不依赖 robocopy，Windows PowerShell 5.1 和 pwsh（含 Linux / macOS）都能跑**。脚本本身只有英文字符，所以不再受 5.1 按系统代码页读脚本的影响；`EngineVersion` 是按文本插进 `.uplugin` 的，其余内容和仓库里逐字节一致。CI 仍用 `pwsh`。
- **发布前自动预检**。`release.yml` 在创建 Release 之前跑 `Tools/preflight.py --zips`，zip 不合格就不发布；非 main 分支和 PR 由 `ci.yml` 跑同一套打包加预检。
- **本地编译的输出放在 `%TEMP%\l1b5N`**。UBT 生成的中间文件路径一旦超过 260 个字符就会编译失败，放在路径较深的目录下会碰到这个限制。
