# IS Stats · 集成战略数值计算

Windows x64 的 [ArkFramework](https://github.com/wuyu8512/ArkFramework) 插件。按词条分类藏品并读取本局练度，对比干员的零甲零抗单体理论 DPS，选中节点后预览敌人生命上限。

[安装方法、计算口径与限制](plugins/is_stats/README.md) · [SHA-256 校验值](releases/SHA256SUMS)

| 版本 | 安装包 | 内容 |
| --- | --- | --- |
| [0.5.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.5.0) | [Windows x64](releases/IS-Stats-0.5.0-win64.zip) | 火陈分段伤害、满场召唤物、总伤与作战内面板、模组核对、密文板与灵感及通宝 |
| [0.4.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.4.0) | [Windows x64](releases/IS-Stats-0.4.0-win64.zip) | 自动按练度列出各技能 DPH 和 DPS、条件藏品开关、攻速倍率与易伤、自动识别层数 |
| [0.3.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.3.0) | [Windows x64](releases/IS-Stats-0.3.0-win64.zip) | 藏品分类、练度及模组、零甲零抗 DPS 对比、洞内与居民作战预览 |
| [0.2.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.2.0) | [Windows x64](releases/IS-Stats-0.2.0-win64.zip) | 理论 DPS、节点预览、藏品效果说明及在场血量 |
| [0.1.0](https://github.com/rudeusgreyrat0908-beep/IS-Stats/tree/release/0.1.0) | [Windows x64](releases/IS-Stats-0.1.0-win64.zip) | 初版，含伤害事件统计和分段计时 |

### 使用 0.5.0

1. 把安装包解压到已安装 ArkFramework 的目录，保留上游的 `damage_meter.dll` 以提供游戏线程调度。
2. 首次安装或从旧版升级时，按[说明](plugins/is_stats/README.md)用附带的 `export_catalog.py` 从本机 ArkStudio 数据生成 V5 版 `is_stats.tsv`。公开包不包含客户端资料和账号数据。
3. 在「集成战略 / 战局分析」顶部选择干员，查看已解锁技能的 DPH、总伤、时长和 DPS。输入「火陈」可找到赤刃明霄陈，输入「水陈」可找到假日威龙陈。展开伤害明细可查看阶段和召唤物贡献。
4. 「藏品与加成」中的「场外加成」按主题显示密文板、灵感、通宝与加工品。当前选中的战斗、已使用的灵感和投出状态会影响预估。按需勾选触发条件。
5. 「作战内面板」显示常态、各技能与召唤物的属性估值。有场上数据时，在同页单列实读属性。
6. 选中战斗后保持节点详情打开，层数自动识别。需要层数修正且没有可靠来源时可手填。点击敌人可查看对该目标的理论输出。

带星号的技能按通用参数估算，特殊机制可能有误差。战前生命值为估算，正式客户端各类特殊节点的自动读取仍需更多实测。第三方框架有账号风险，请在离线或获授权环境中使用。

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

编译输出在框架的 `dist/plugins/is_stats.dll`。构建时会运行 C++ 模型和无界面 ImGui 测试。用 Python 3.10 以上运行 `python tests/test_catalog.py` 可单独测试索引生成逻辑。生成 V5 索引后，还可向 `build/release/tests/is_stats_tests.exe` 和 `build/release/tests/is_stats_ui_tests.exe` 分别传入 TSV 路径，核对本机数值与界面。
