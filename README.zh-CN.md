<div align="center">

# Sony α7R II 模拟器

**只需 Sony 官方 4.01 Windows 更新包，即可在 QEMU 启动原厂相机界面。无需真机、NAND 备份或现成的 SD 卡镜像。**

[English](README.md) · [构建指南](docs/BUILD.md) · [启动指南](docs/RUN.md) · [验证结果](STATUS.md) · [硬件研究](docs/reference/RE_FRONTEND.md)

<img src="docs/images/a7r2-playback-lake.png" width="640" alt="模拟器重启后，原厂回放界面显示第二张湖景照片">

*重启模拟器后从虚拟 SD 卡打开第二张照片。湖景为自制测试图。*

</div>

## 目前能做什么

`sony-a7r2` 面向 Sony ILCE-7RM2 4.01，使用 QEMU 10.1.0 模拟 CXD90014（BIONZ X）平台。自定义启动环境加载原厂内核和相机软件，菜单、媒体数据库、文件写入和回放由原厂程序处理。

| 功能 | 已验证的范围 |
| --- | --- |
| 操作和取景 | 原厂菜单、按键、动态灰阶图或自选场景 |
| 快门与防抖 | 半按、全按、曝光和读出流程，防抖控制器的启动与模式应答 |
| 静态照片 | 7952 × 5304 JPEG 和 LibRaw 可解码的压缩 ARW |
| 回放 | 分两次拍摄，退出后重新启动，能在两张照片之间翻页 |
| 原厂录像 | 4K 25p 有监看画面与 REC 标志，停止录制仍会卡住 |
| 可选宿主机录像 | 1080p、4K 编码、独立测试卡写入与屏幕回放，含静音轨 |

真实传感器、完整 ISP 显影和防抖机构运动仍未实现。JPEG 和 RAW 使用同一模拟场景，二者分别生成。回放显示的是相机文件中的嵌入预览。

## 第一步，先跑不需要固件的测试

按[构建指南](docs/BUILD.md)准备编译环境。在本目录执行以下命令。完整测试共 42 项，部分录像用例需要 Pillow 和支持 MP4 LPCM 的 FFmpeg。

```sh
./setup-qemu.sh
(cd qemu/build && ../configure --target-list=arm-softmmu --disable-docs --disable-werror --enable-plugins)
ninja -C qemu/build qemu-system-arm
python3 -B -m unittest discover -s tests
```

## 第二步，从官方更新包启动

先[编译 ARM 辅助程序](docs/BUILD.md#build-the-guest-helper)，再按[启动指南](docs/RUN.md#install-the-unpacking-dependency)准备 Python 环境并安装 fwtool.py。将自己的 `Update_ILCE7RM2V401.exe` 放入 `firmware/`，在虚拟环境里运行以下命令。

```sh
python tools/unpack_a7r2.py
python tools/prepare_a7r2.py --synthetic
export A7R2_SYNTHETIC=CX79500_UC2
./tools/run_a7r2.sh -icount shift=1,sleep=off \
  -M still-capture=on,sd-uhs-u3=on \
  -global cxd90014-aif.lv-source=ramp
```

解包工具校验完整安装包，不执行 EXE。运行文件和 4 GiB FAT32 虚拟卡保存在 `artifacts/state/synthetic/CX79500_UC2/`。重新打开终端后，再执行最后两条命令即可。首次启动需要几分钟，按回车创建媒体数据库，完成后再次确认。

| 首次建库 | 动态灰阶取景 |
| :---: | :---: |
| ![原厂创建数据库提示](docs/images/a7r2-updater-first-boot.png) | ![建库后原厂取景界面](docs/images/a7r2-updater-live.png) |

启动脚本显式启用 `research-hle=on` 和本地提取的控制器应答。美区和中国区都已验证拍摄与回放。简体中文使用 `python tools/prepare_a7r2.py --synthetic --region CX79501_CN2` 生成配置，再设置 `export A7R2_SYNTHETIC=CX79501_CN2`。旧版中国区镜像缺少工作分区字体，重新生成前先备份并移走该配置目录。[运行指南](docs/RUN.md#other-profiles-and-existing-dumps)

![简体中文菜单](docs/images/a7r2-menu-cn.png)

## 第三步，拍一张照片

默认取景是动态灰阶图，拍摄结果为彩条。也可以先关闭模拟器，在同一终端用以下命令加载湖景或自己的照片。

```sh
python tools/a7r2_scene.py docs/images/a7r2-raw-lake.png -M sd-uhs-u3=on
```

按 **M** 进入菜单，用方向键和回车确认。设置 3:2、最大尺寸、压缩 RAW + JPEG。按住 **S** 半按快门，再按空格全按，先松开空格后松开 S。等待写卡结束，按 **P** 回放，用左右键翻页。

退出模拟器后，可按[验证步骤](docs/RUN.md#check-the-files)检查同名的 ARW 和 JPEG。请将升级包、NAND、Backup.bin、运行日志、内存转储、反编译结果和带原始元数据的照片保留在本地。

## 第四步，录制和回放测试视频

关闭前一个窗口，在同一终端运行。请安装 Pillow 以及支持 libx264、MP4 LPCM 的 FFmpeg 和 ffprobe。

```sh
python tools/a7r2_movie.py --preset uhd25-100 --pan --sdma docs/images/a7r2-raw-lake.png
```

按 **R** 开始，再按 **R** 停止。等待终端显示 `HOST HLE SAVED`，按 **P** 回放最近一段，按 **Shift+P** 使用原厂照片回放。样片存入 `artifacts/movies/`。选择 `hd25` 即可测试 1080p。

画面上的 HOST HLE 表示由宿主机编码和解码。视频写入独立测试卡，音轨为静音。原厂机内录像和 XAVC S 兼容性仍待验证。详见[模式、码率和 SD 控制器测试](docs/MOVIES.md)。

项目基于 Oein、Kagander、voxivoid 和 AlphaPrism 社区的工作，并参考了 Gimmer268 的同固件研究。详见[作者与来源](NOTICE.md)和 [GPL v2 许可证](LICENSE)。本项目与 Sony 无隶属关系。
