# 安全策略

Eternal Firmament OS 的安全报告流程、PGP 公钥与联系方式。可以与 [README.md](README.md) 一起阅读。

安全问题的公开讨论会放大风险，所以这个项目**只接受私下报告**：发现漏洞、越权、内存破坏、可被利用的内核缺陷，请不要开 issue、不要发公开帖子，直接按下面的方式发邮件。

### 联系方式

- 安全报告邮箱：**jssntsbczmfzfc2622@foxmail.com**（与本仓库 PGP 公钥的 UID 一致）
- 日常联系邮箱：jssntsbczmfzfc2622@qq.com（仓库顶部公示地址，同一人）
- 仓库：<https://github.com/myos-Lu/Eternal-Firmament>

### PGP 公钥

| 项 | 值 |
| --- | --- |
| UID | Lu Ziyang `jssntsbczmfzfc2622@foxmail.com` |
| 指纹 | `6026 7A39 BF35 51CE 3CEB  2670 41AB AF67 5659 819E` |
| 无空格指纹 | `60267A39BF3551CE3CEB267041ABAF675659819E` |
| 主钥 | RSA 4096 [SC]（签名 / 认证） |
| 子钥 | RSA 4096 [E]（加密） |
| 有效期 | 2026-07-22 至 2027-07-22 |

公钥单独放在仓库根目录的 [`public-key.asc`](public-key.asc)，纯 ASCII armored，点开即可下载，也可以直接：

```
gpg --import public-key.asc
```

只想拿文件不进页面，用 Raw 地址：
<https://raw.githubusercontent.com/myos-Lu/Eternal-Firmament/main/public-key.asc>

### 报告安全问题时如何加密邮件

1. 先导入并核对公钥。**指纹必须逐位对上**，对不上就不要用这把钥：

   ```
   gpg --import public-key.asc
   gpg --fingerprint jssntsbczmfzfc2622@foxmail.com
   ```

   期望输出里有 `6026 7A39 BF35 51CE 3CEB 2670 41AB AF67 5659 819E`。

2. 把报告写成文件再加密（不要把正文直接贴进 `--encrypt` 的 stdin，容易把换行吃掉）：

   ```
   gpg --output report.txt.asc --encrypt --armor \
       --recipient jssntsbczmfzfc2622@foxmail.com report.txt
   ```

   加密后的 `report.txt.asc` 是纯 ASCII，可以直接贴进邮件正文或作为附件。

3. 邮件本身这样组织：
   - 主题：`[SECURITY] <一句话标题>`，不要写具体漏洞细节；
   - 正文：可以明文的只有三样——受影响的版本或提交号（如 `0272b4f`）、影响面的一句话概括（如「用户态可越权读内核内存」）、以及你希望怎么署名；
   - 附件：`report.txt.asc`，复现步骤、PoC、崩溃现场的寄存器与栈、gdb 输出全放在加密内容里；
   - 如果这次报告**不能**加密（比如手上没有可用的 gpg 环境），请先只发主题和一句话概括，说明「需要明文或其它渠道沟通」，再约定下一步，不要直接把利用代码明文发出来。

4. 我不会索要私钥、不会要求你把 PoC 上传到第三方平台，也不会用非上表邮箱回复安全报告。收到不符合上述形式的邮件，会先回信确认身份再继续。

5. 确认收到后会尽快回复并同步修复进度；修复提交里可以按你的要求署名或匿名致谢。

本仓库的 PGP 公钥与作者另一个项目 [qingzhou](https://github.com/myos-Lu/qingzhou) 的 `SECURITY.md` 公布的是同一把钥，指纹可以交叉验证。
