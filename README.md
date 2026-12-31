# IS Stats · 集成战略数值计算

Windows x64 的 [ArkFramework](https://github.com/wuyu8512/ArkFramework) 插件。按词条分类藏品并读取本局练度，对比干员的零甲零抗单体理论 DPS，选中节点后预览敌人生命上限。

[安装方法、计算口径与限制](plugins/is_stats/README.md) · [SHA-256 校验值](releases/SHA256SUMS)

| 版本 | 安装包 | 内容 |
| --- | --- | --- |
| [0.3.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.3.0) | [Windows x64](releases/IS-Stats-0.3.0-win64.zip) | 藏品分类、练度及模组、零甲零抗 DPS 对比、洞内与居民作战预览 |
| [0.2.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.2.0) | [Windows x64](releases/IS-Stats-0.2.0-win64.zip) | 理论 DPS、节点预览、藏品效果说明及在场血量 |
| [0.1.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.1.0) | [Windows x64](releases/IS-Stats-0.1.0-win64.zip) | 初版，含伤害事件统计和分段计时 |

### 使用 0.3.0

1. 把安装包解压到已安装 ArkFramework 的目录，保留上游的 `damage_meter.dll` 以提供游戏线程调度。
2. 首次安装或从 0.2 升级时，按[说明](plugins/is_stats/README.md)用附带的 `export_catalog.py` 从本机 ArkStudio 数据生成 `is_stats.tsv`。公开包不包含客户端资料和账号数据。
3. 打开「集成战略 / 战局分析」。在「理论 DPS」中展开「本局干员对比」。选中战斗后保持节点详情打开，或筛选「洞内作战」「居民作战」手选关卡，点击敌人可带入试算。

节点血量为战前估算。正式客户端的地图自动识别仍待完整实测。部分技能可载入预设，复杂机制需手动调整。第三方框架有账号风险，请在离线或获授权环境中使用。

### 从源码构建

基于 wuyu8512/ArkFramework 的版本 127f1f3，采用 GNU GPL v3。补丁增加插件和测试构建目标，并允许测试宿主在隐藏窗口进行渲染自测。

使用 Git 和 Zig 0.15.2，确保 zig 在 PATH 中。从本仓库根目录打开 PowerShell，在同级空目录检出框架。

```powershell
$patch = (Resolve-Path ./framework.patch).Path
git clone https://github.com/wuyu8512/ArkFramework.git ../ArkFramework
git -C ../ArkFramework checkout 127f1f310a72425bc384c4c3947bc1374ddd76cf
git -C ../ArkFramework apply --ignore-space-change $patch
Copy-Item -Recurse ./plugins/is_stats ../ArkFramework/plugins/
Copy-Item ./tests/is_stats*.cpp ../ArkFramework/tests/
../ArkFramework/build.ps1 -Release
```

编译输出在框架的 `dist/plugins/is_stats.dll`。构建时会运行 C++ 模型和无界面 ImGui 测试。用 Python 3.10 以上运行 `python tests/test_catalog.py` 可单独测试索引生成逻辑。
