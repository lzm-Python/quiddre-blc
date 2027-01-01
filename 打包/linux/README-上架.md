# 把 blc 发到 Linux：现状、能走的渠道、怎么走

这份说明对应 1.9.10。结论先写在前面：

- **deb 包已经能用**，本机（Ubuntu 系）装完直接 `blc 程序.bl` 就能编，不用设任何环境变量。
- **Flathub 能上，但只能用 Sdk 运行时**（因为 blc 要靠本机 C 编译器出产物），清单已写好，还差一次真机 `flatpak-builder` 验和提 PR。
- 国内商店（深度/UOS、openKylin、星火）收的是 deb，现成的包直接能提交，这是最快见效果的渠道。

## 一、包里的东西

```
dist/blc_1.9.10_amd64.deb
  /usr/bin/blc
  /usr/share/blc/blrt.c  blrt.h  qk/*        ← 编译时必用的运行时源码
  /usr/share/applications/blc.desktop
  /usr/share/icons/hicolor/scalable/apps/io.github.lzm_python.blc.svg
  /usr/share/metainfo/io.github.lzm_python.blc.metainfo.xml
  /usr/share/man/man1/blc.1.gz
  /usr/share/doc/blc/copyright
```

依赖写的是 `gcc | tcc, libc6-dev | libc-dev`（必须，blc 只是把 .bl 转成 C，最后一步调本机编译器），
`Recommends` 里是数据库/图形/https 才需要的 `libsqlite3-dev, libx11-dev, libxft-dev, libcurl4`。

## 二、怎么打

```bash
bash 打包/linux/build-deb.sh          # 产物在 dist/blc_<版本>_amd64.deb
```

版本号取自 `blc --version`，不写第二处。

## 三、装完为什么能找到运行时

blc 找 `blrt.c` 的顺序（1.9.10 起）：

1. `--rt 目录` 显式指定
2. 环境变量 `BL_RT`
3. blc 自己所在目录
4. 同目录下的 `blc-src/`（源码树里直接跑的情况）
5. `/usr/share/blc`、`/usr/local/share/blc`、`/app/share/blc`（Flatpak）、`/opt/blc`

第 5 条就是为打包加的，所以 deb 装到 `/usr/bin` 之后不需要任何配置。
本机实测：`dpkg -i` 之后在任意目录 `blc hello.bl -o /tmp/hi` 直接出可执行文件。

## 四、各渠道怎么走

### 1. 深度/UOS 应用商店、openKylin 商店、星火商店（建议先走这个）

都是收 deb、人工/机器审一遍就上架，且允许声明 `Depends: gcc`。

- 深度/UOS：开发者后台 https://dev.chinauos.com 注册 → 建应用 → 传 deb → 填桌面文件与截图 → 提审。
  要求：`Package`、`Version`、`Architecture: amd64`、desktop 文件、图标齐全（本包已备）。
- 星火商店（Deepin 社区）：https://gitee.com/spark-store-project/spark-store 提 issue/PR 带包即可。
- openKylin：软件商店开发者入口提交 deb。

### 2. Ubuntu / Debian 系：自建 apt 源（当天就能用）

把 deb 放到 GitHub Pages 或服务器，`dpkg-scanpackages` 出 `Packages.gz`，用户加一行 source 即可。
脚本没写死在这份说明里，需要的话在 `打包/linux/` 下补一个 `make-repo.sh`。

### 3. Flathub（清单已写：`io.github.lzm_python.blc.yml`）

关键点：**运行时必须用 `org.freedesktop.Sdk`**，不能用 `org.freedesktop.Platform`。
原因很实在——blc 生成产物要调 gcc 和 libc 头文件，Platform 运行时里没有。
Flathub 允许开发工具用 Sdk 运行时（GNOME Builder 就是这么发的）。

清单里两件事要留意：

- quickjs 作为独立 module 从 bellard.org 拉源码编 `libquickjs.a`（sha256 已填真值）。
- 沙箱里 `/tmp` 是私有的，blc 把中间 C 源码写 `/tmp` 没问题，因为 gcc 也在沙箱里跑；
  但用户要编译的项目目录必须能读写，所以 `finish-args` 给了 `--filesystem=home`。

提交流程：

1. 先给这个版本打 tag（`git tag v1.9.10 && git push origin v1.9.10`），把清单里的 `commit:` 换成 tag。
2. 本地验一遍：
   ```bash
   flatpak-builder --force-clean --user --install-deps-from=flathub \
       --repo=/tmp/blc-repo /tmp/build-dir 打包/linux/io.github.lzm_python.blc.yml
   flatpak run --command=blc io.github.lzm_python.blc --version
   ```
3. fork `flathub/flathub`，从 `new-pr` 分支开 PR，只加
   `io.github.lzm_python.blc.yml` + `flathub.json`（可选）。
4. 等 CI 过 + 审核。

### 4. AppImage / Snap

暂时不建议：两个都得把 gcc 一起塞进去，体积翻到 200 MB 以上，收益不如 deb。

## 五、上架前清单（自查）

- [x] 二进制能在干净 Ubuntu 上装完直接跑（已实测 dpkg -i）
- [x] desktop 文件（Terminal=true，Development;Building;）
- [x] 512×512 可缩放图标
- [x] AppStream metainfo（含 1.9.10 与 1.9.9 两条 release）
- [x] man 页
- [x] MIT 许可证随包
- [ ] 商店要的截图（需要一张 `blc 程序.bl` 出产物的终端截图，和一张 QK 画布程序运行的窗口截图）
- [ ] Flathub 的 tag 与本地 flatpak-builder 验证
