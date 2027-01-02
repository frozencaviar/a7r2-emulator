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
| [取景、测光与色彩](docs/OPTICS.md#metering-and-exposure) | 原厂菜单、按键、动态灰阶图或自选场景。可开启彩色取景、模拟曝光反馈、白平衡、色彩矩阵和 96 点 Gamma 曲线 |
| [E 卡口镜头](docs/OPTICS.md) | AF-S、AF-C、DMF、MF，支持对焦环与放大辅助。AF-C 仍有振荡，放大画面固定在中央 |
| [相位检测](docs/PDAF.md) | 使用自备校准数据后可验证镜头识别和相位区域显示。尚未取得有效相位帧，当前合焦依靠反差统计 |
| 快门（SIO3） | 半按、全按、曝光和模拟读出流程 |
| 机身防抖（IBIS，SIO4） | 已模拟启动和模式应答，尚未运行防抖控制器固件或模拟传感器运动 |
| SD 存储 | 4 GiB FAT32 虚拟卡，可选 UHS-I 模式协商到 SDR50，卡片上报 U3，未验证真机写入速度 |
| 静态照片 | 7952 × 5304 JPEG 和 LibRaw 可解码的压缩 ARW |
| 照片回放 | 分两次拍摄，退出后重新启动，能在两张照片之间翻页 |
| [原厂 4K 录像](docs/MOVIES.md#record-a-short-4k-clip) | 启用 Beaune 后，同一次开机连续录制五段 4K 25p 短片。另两次测试分别验证了 24 秒静音录像和两段带立体声的录像 |
| [原厂 4K 回放](docs/MOVIES.md#replaying-a-dma-refill) | 7.68 秒短片的 192 帧按序显示，256 个音频块全部输出。一档快进和快退均正常关闭，按 **P** 可返回取景 |
| 可选宿主机录像 | 1080p、4K 编码、独立测试卡写入与屏幕回放，含静音轨 |

真实传感器、完整 ISP 显影和防抖机构运动仍未实现。JPEG 和 RAW 使用同一模拟场景，二者分别生成。照片回放使用文件中的嵌入预览。

## 第一步，先跑不需要固件的测试

按[构建指南](docs/BUILD.md)准备编译环境，在本目录执行以下命令。默认测试无需相机文件。部分录像用例需要 Pillow 和支持 MP4 LPCM 的 FFmpeg，缺少本地素材的测试会跳过。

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

## 试用模拟镜头

完成更新包启动准备后，按[镜头实验指南](docs/OPTICS.md#run-the-fixture)启用 35 mm F2.8 模拟镜头。可以半按快门、调整模拟主体距离、转动对焦环，或改变光照观察自动曝光。上述功能无需真机校准文件。

| 反差合焦 | DMF 放大至 8.1 倍 |
| :---: | :---: |
| ![彩条上的绿色合焦框](docs/images/a7r2-af-s-lock.png) | ![DMF 放大辅助](docs/images/a7r2-dmf-81.png) |

下面是单独使用自备校准文件的实验。保持 28 mm、F3.5、全画幅 42M 和广域对焦，仅改变模拟镜头 ID。右图匹配到固件内的镜头配置，开启相位检测区域显示后出现大框。两组都没有测到有效相位帧。[查看开关对照与固件记录](docs/PDAF.md#lens-id-and-the-area-display)

![相同焦距和光圈下，镜头 ID 对区域显示的影响](docs/images/a7r2-phase-id-only.png)

## 第四步，使用原厂录像和回放界面

按[运行指南](docs/RUN.md#try-the-4k-recorder-and-player)准备单独的 PAL 测试配置和虚拟卡，选择 XAVC S 4K 25p 100M。按[短片实验步骤](docs/MOVIES.md#record-a-short-4k-clip)分别启动 Beaune 和 QEMU。按 **R** 开始，再按 **R** 停止，等待 REC 消失并完成写卡。测试短片回放时按[回放步骤](docs/MOVIES.md#beaune-playback)重启，按 **P** 选择短片，按 **回车** 播放。

![原厂播放器一档快进和一档快退，右栏为退出后恢复取景](docs/images/a7r2-trick-play.png)

按照[变速回放步骤](docs/MOVIES.md#first-speed-fast-forward-and-rewind)启用场同步，播放中按一次 **右** 或 **左**。上图两行分别来自两次冷启动。快进选中第 26、98、170 帧，快退选中第 26、2 帧，帧号从 0 开始。两次均收到正常关闭应答。更高档位、慢放和逐帧操作仍待验证。

启用[共用场景](docs/MOVIES.md#shared-scene-p-skip-and-stereo-audio)后，取景、录像和两种尺寸的缩略图共用图源。`--wav-input` 接受 48 kHz 双声道 PCM16，`--wav-output` 将回放音频写入 WAV。回放使用 FFmpeg 重建画面和 QMP 控制时间，尚未接入宿主机扬声器。[图片序列](docs/MOVIES.md#motion-compensated-image-sequences)使用宿主机 libx264 编码。

24 秒静音录像的 600 帧已在宿主机逐帧验证，原厂连续回放验证了另一段带立体声的 192 帧短片。模拟器运行速度低于实时。一次 25.44 秒录像的文件通过校验，但控制器在关闭时出错。详见[机型对比和验证范围](docs/MOVIE_COMPARISON.md)。

## 可选的宿主机录像

关闭前一个窗口，在同一终端运行。请安装 Pillow 以及支持 libx264、MP4 LPCM 的 FFmpeg 和 ffprobe。

```sh
python tools/a7r2_movie.py --preset uhd25-100 --pan --sdma docs/images/a7r2-raw-lake.png
```

按 **R** 开始，再按 **R** 停止。等待终端显示 `HOST HLE SAVED`，按 **P** 回放最近一段，按 **Shift+P** 使用原厂照片回放。样片存入 `artifacts/movies/`。选择 `hd25` 即可测试 1080p。

画面上的 HOST HLE 表示由宿主机编码和解码。视频写入独立测试卡，音轨为静音。原厂相册无法访问这张卡上的视频。详见[模式、码率和 SD 控制器测试](docs/MOVIES.md)。

项目基于 Oein、Kagander、voxivoid 和 AlphaPrism 社区的工作，并参考了 Gimmer268 的同固件研究。详见[作者与来源](NOTICE.md)和 [GPL v2 许可证](LICENSE)。本项目与 Sony 无隶属关系。
