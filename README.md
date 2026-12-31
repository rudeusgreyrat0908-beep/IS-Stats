# IS Stats · 集成战略数值计算

当前版本 **v0.1.0**，适用于 Windows x64。阅读[中文使用说明和限制](plugins/is_stats/README.md)，或[下载此版本](releases/IS-Stats-0.1.0-win64.zip)。

## 从源码构建

本仓库只保存插件和测试。基于 [wuyu8512/ArkFramework](https://github.com/wuyu8512/ArkFramework) 的版本 127f1f3，遵循仓库内的 GNU GPL v3。框架、游戏资源和账号数据均不随插件分发。使用第三方框架有账号风险，建议只在离线或授权环境测试。

在 PowerShell 中从本仓库根目录运行以下命令。需要 Git、Zig 0.15.2，确保 zig 在 PATH 中，使用新的 ArkFramework 工作目录。

\`\`\`powershell
git clone https://github.com/wuyu8512/ArkFramework.git ../ArkFramework
git -C ../ArkFramework checkout 127f1f310a72425bc384c4c3947bc1374ddd76cf
git -C ../ArkFramework apply --ignore-space-change ../IS-Stats/framework.patch
Copy-Item -Recurse ./plugins/is_stats ../ArkFramework/plugins/
Copy-Item ./tests/is_stats*.cpp ../ArkFramework/tests/
../ArkFramework/build.ps1 -Release
\`\`\`

补丁增加插件构建和测试目标，并允许测试宿主在隐藏窗口中做渲染自测。编译输出在框架的 \`dist/plugins/is_stats.dll\`。插件依赖相同 ABI 的 ArkImGui 和上游 damage_meter。每个版本的压缩包都有 [SHA-256 校验值](releases/SHA256SUMS)。

v0.1.0 包含初版战斗事件统计、藏品加成和在场敌人血量。
