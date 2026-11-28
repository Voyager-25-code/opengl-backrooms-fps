# 第一人称低恐“后室（Backrooms）”程序化场景

计算机图形图像处理课程 · 上机作业
C++ / OpenGL 3.3 Core / GLFW / GLAD / GLM / Visual Studio 2026 (v145) / x64

---

## 一、项目简介

本程序实时渲染一条可自由行走的“后室”迷宫：每次启动按随机种子生成一次全新布局（含上下坡、平地、≥6 条走廊、多个转角与岔路），玩家以第一人称用 WASD + 鼠标漫游，屏幕右上角实时显示俯视小地图，窗口标题实时显示 FPS 与相机坐标。

* 几何（地面 / 天花板 / 墙 / 灯板）全部由代码程序化生成，**没有任何外部模型文件**。
* 贴图（地毯、黄墙纸、矿棉天花板、荧光灯板、远处人影）全部由代码程序化生成（fbm 噪声 + 条纹 + 污渍），**没有任何图片素材**。
* 着色器独立成 `.vert` / `.frag` 文件，运行时从磁盘读取并编译，不写死在 C++ 字符串里。

---

## 二、目录结构与各代码文件的作用

```
opengl-backrooms-fps/
├── README.md                 本文件：项目说明、编译运行方法、代码作用说明
├── .gitignore                忽略编译中间产物
├── src/
│   ├── main.cpp              主程序：场景生成、网格构建、光照、雾、碰撞、小地图、主循环
│   ├── Camera.h              第一人称相机（LearnOpenGL 风格）：位置 / 朝向 / 欧拉角 / 视图矩阵
│   ├── Shader.h              着色器封装：从磁盘读 .vert/.frag → 编译链接 → uniform 设置
│   └── glad.c                GLAD 的实现文件（OpenGL 3.3 函数指针加载，第三方）
├── shaders/
│   ├── scene.vert            场景顶点着色器：世界坐标 / 法线 / UV 输出
│   ├── scene.frag            场景片元着色器：多光源漫反射 + 距离衰减 + 指数雾 + 暗角 + 胶片颗粒
│   ├── ui.vert               小地图 UI 顶点着色器：屏幕空间正交投影
│   └── ui.frag               小地图 UI 片元着色器：纹理采样 + 外框描边
├── project/                  Visual Studio 工程（可直接打开 .sln）
│   ├── BackroomsDemo.sln
│   └── BackroomsDemo.vcxproj
└── docs/
    ├── 上机报告.docx          实验报告（含不少于 6 张真实运行截图与设计意图说明）
    ├── 环境搭建说明.txt        OpenGL 开发环境搭建记录（CMake / GLFW 编译 / 工程属性）
    └── screenshots/           运行截图原图（PNG，1280×720）
```

### 1. `src/main.cpp`（核心，约 1.7k 行）

按功能分块，每块前都有注释标题：

| 代码块 | 作用 |
| --- | --- |
| `hash21 / vnoise / fbm` | 程序化噪声：哈希随机、值噪声、分形布朗运动（fBm），所有贴图的噪声来源 |
| `makeCarpet` | 生成潮湿地毯贴图：fBm 底色 + 纤维纹 + 水渍暗斑 + 细碎颗粒 |
| `makeWallpaper` | 生成老旧黄墙纸贴图：竖条纹 + 泛黄污渍 + 无方向污渍斑（世界坐标 UV，跨格连续、不产生横向条纹） |
| `makeCeiling` | 生成矿棉天花板贴图：噪点 + 板缝（每 64 像素一条）+ 泛黄污渍 |
| `makeLamp` | 生成荧光灯板贴图：中间亮、两端收光，做出灯管的辉光 |
| `makeFigure` | 生成远处人影剪影（RGBA）：椭圆头 + 梯形身体 + 边缘模糊 alpha |
| `generateMaze` | 随机 DFS 迷宫：27×27 网格；再随机开洞（12%）形成回路与岔路；保证连通 |
| `heightAt` | 分段地形高度：前段平地、中段下坡、再平地、末段上坡（对应“上下坡 + 平地”） |
| `placeLights` | 按 ≥5 m 最小间距撒 14 盏荧光灯，每 5 盏坏 1 盏（坏灯变暗、范围更小） |
| `buildShots` | 自动挑选 7 个取景机位（起点、最长直廊、下坡、上坡、三岔口、暗区、死胡同人影） |
| `addQuad` | 把 4 个顶点拆成 2 个三角形写入顶点数组（含法线与 UV） |
| `buildScene` | 逐格生成地面 / 天花板 / 墙（只在“可走格 ↔ 实心格”边界生成墙，朝向可走侧），并放置灯板与人影 billboard |
| `uploadMesh` | 创建 VAO/VBO 并设置位置、法线、UV 三个顶点属性 |
| `resolveCollision` | 圆（玩家半径 0.30 m）与实心格的碰撞推出，保证不穿墙；再做世界边界钳制 |
| `framebuffer_size_callback` | 窗口尺寸变化时更新视口与宽高比 |
| `parseArgs` / 主函数 | 命令行参数（`--seed` `--tour` `--view` `--printmap` `--timeout` `--size`），创建窗口、加载贴图与着色器、进入主循环 |
| 主循环 | 处理输入 → 相机更新 → 碰撞 → 上传 12 盏最近光源 → 画场景 → 画小地图 → 标题栏刷新 FPS / 坐标 |

### 2. `src/Camera.h`

第一人称相机的实现：由 yaw / pitch 计算 `Front / Right / Up` 三个正交基向量，`GetViewMatrix()` 返回 `lookAt` 视图矩阵；处理鼠标移动累加角度并限制俯仰角在 ±89°。

### 3. `src/Shader.h`

着色器工具类：`Shader(const char* vsPath, const char* fsPath)` 从磁盘读取两个着色器源文件、编译、链接，失败时打印编译/链接日志；提供 `use()` 以及 `setBool/setInt/setFloat/setVec3/setMat4` 等 uniform 设置接口。

### 4. `shaders/scene.vert`

把顶点位置变换到世界空间与裁剪空间，输出世界坐标（片元里算光照/雾用）、世界法线与 UV。

### 5. `shaders/scene.frag`

* 采样贴图得到 albedo（乘 `uTint`）；
* 12 个点光源循环：`att = (1 - d/range)^1.5` 距离衰减 + `(0.50 + 0.50·N·L)` 半兰伯特；
* 环境光 `albedo * 0.45`，保证暗处仍有轮廓；
* `exp(-(density·dist)²)` 指数雾把远处走廊吞进雾色；
* 屏幕空间暗角 + 极轻胶片颗粒；
* `uEmissive` 大于 0.5 时直接输出自发光（荧光灯板）。

### 6. `shaders/ui.vert` / `shaders/ui.frag`

屏幕空间正交投影绘制右上角小地图纹理：UI 着色器采样 27×27 的俯视地图纹理，并给面板描一圈外框。

### 7. `src/glad.c`

GLAD 生成的实现文件，负责加载 OpenGL 3.3 的函数指针（第三方代码，非自写）。

---

## 三、编译与运行

### 1. 依赖

* Visual Studio 2022/2026（MSVC，x64）
* GLFW 3.4（静态库 `glfw3.lib` / Debug 版 `glfw3d.lib`）
* GLAD（OpenGL 3.3 Core）
* GLM 0.9.8.5（头文件库）

### 2. 目录约定

工程属性里默认在 `D:\上机准备\OpenGL\` 下寻找头文件与库：

```
D:\上机准备\OpenGL\include\   GLFW/ glad/ KHR/ glm/
D:\上机准备\OpenGL\libs\      glfw3.lib  glfw3d.lib
```

如放在别处，请在 `project/BackroomsDemo.vcxproj` 的“附加包含目录 / 附加库目录”里改成自己的路径。

### 3. 链接库

`glfw3.lib`（Debug 用 `glfw3d.lib`）、`opengl32.lib`，以及 GLFW 静态链接必需的 `user32.lib`、`gdi32.lib`、`shell32.lib`
（原实验文档只写了前两个，实际静态链接会报 `glfw3.lib` 未解析的外部符号，需补后三个）。

### 4. 运行

```
BackroomsDemo.exe                 正常游玩（鼠标锁定，WASD 移动，Shift 加速，ESC 退出）
BackroomsDemo.exe --seed 20261128 指定随机种子复现同一张地图
BackroomsDemo.exe --printmap      控制台打印 ASCII 地图、起点、14 盏灯坐标、人影位置
BackroomsDemo.exe --tour 3        把相机放到第 3 个预设机位（截图用）
BackroomsDemo.exe --view x z yaw pitch   任意指定相机位姿
```

`shaders/` 目录需与 exe 的相对位置保持不变（程序会在 exe 同级、上级、上上级目录查找 `shaders/scene.vert`）。

---

## 四、实现要点

1. **布局随机且连通**：随机 DFS 生成完美迷宫 → 随机打通 12% 的墙形成回路与岔路。DFS 本身即生成树，全图天然连通；出生点取全图最长直走廊的中段，朝向取四方向中直行最远的一侧。
2. **地形起伏**：`heightAt(x)` 按 x 分段给高度，形成“平地 → 下坡 → 平地 → 上坡”，地面与天花板顶点跟随高度，墙体上下边随高度倾斜。
3. **走廊与转角**：27×27 网格、格宽 1.6 m、层高 3.0 m，天然形成 6 条以上长走廊、多个 90° 转角与至少一个三岔路口。
4. **光照**：14 盏荧光灯，按距离选最近 12 盏传进着色器；每 5 盏坏 1 盏（`range` 6 m、亮度 0.55），正常灯 `range` 12 m、亮度 2.2；距离衰减 + 半兰伯特 + 环境光。
5. **雾**：指数平方雾 `exp(-(0.038·d)²)`，雾色取偏暖的暗褐 `(0.105, 0.098, 0.078)`，可见距离压到 25~30 m，制造“看不到尽头”的低恐感。
6. **低恐而非强恐**：只有灯位不均（每 5 盏坏 1 盏）、指数雾、屏幕暗角、极轻胶片颗粒，以及死胡同尽头一个不会动的半透明人影（billboard，剪影贴图）；没有 jump scare、没有闪烁频闪、没有血腥元素。
7. **交互与信息**：WASD + 鼠标视角，圆-格碰撞不穿墙；标题栏每 0.25 s 刷新 `FPS | Pos(x, y, z)`；右上角 210 px 小地图显示整张迷宫、玩家红点与朝向短线。

---

## 五、上机要求对照

| 要求 | 实现位置 |
| --- | --- |
| 独立 .vert/.frag 从磁盘读取 | `Shader.h` + `shaders/*.vert|frag` |
| 几何全部程序化 | `generateMaze` + `buildScene` + `addQuad` |
| 贴图全部程序化 | `makeCarpet` / `makeWallpaper` / `makeCeiling` / `makeLamp` / `makeFigure` |
| 每次随机布局 | `--seed` 缺省用系统时间，随机 DFS + 随机开洞 |
| 含上下坡与平地 | `heightAt()` |
| ≥6 条走廊、多转角、≥1 分支、连通可行走 | 27×27 迷宫 + 12% 开洞 + BFS 连通校验 |
| 第一人称 WASD | `Camera.h` + 主循环输入处理 |
| 碰撞不穿墙 | `resolveCollision()` |
| 雾 | `scene.frag` 指数雾 |
| ≥2 个点光源、距离衰减、对应荧光灯 | `placeLights()` + `scene.frag` 12 光源循环 + 灯板发光贴图 |
| 标题栏 FPS 与相机坐标 | 主循环 `glfwSetWindowTitle` |
| 右上角俯视小地图 | `ui.vert` / `ui.frag` + 每帧更新 27×27 纹理 |
| 禁止强闪/血腥/强恐 | 灯光缓慢呼吸、无 jump scare、无人影追逐 |

---

## 六、运行截图

以下截图均为 Release 版本实际运行时的窗口截屏（种子 20261128，窗口 1280×720），未做任何后期处理；标题栏同时显示当帧 FPS 与相机坐标。

![起点长走廊](docs/screenshots/01_起点长走廊.png)
*图 1　出生点：最长直走廊中段，最近一盏灯提供强光，远端渐暗*

![最长直廊](docs/screenshots/02_最长直廊.png)
*图 2　最长直廊纵深，灯位间隔 5 m 以上，远景被指数雾吞没*

![下坡走廊](docs/screenshots/03_下坡走廊.png)
*图 3　下坡段：地形整体下沉 0.2 m，天花板相对被压近*

![上坡走廊](docs/screenshots/04_上坡走廊.png)
*图 4　上坡段：仅环境光照明，仍能辨认墙纸竖纹与地毯污渍*

![三岔路口](docs/screenshots/05_三岔路口.png)
*图 5　三岔路口：右侧通道被照亮、左侧落入暗部*

![侧向岔口走廊](docs/screenshots/06_侧向岔口走廊.png)
*图 6　带侧向开口的走廊：两侧各一盏灯，双向照明*

![死胡同尽头的人影](docs/screenshots/07_死胡同尽头的人影.png)
*图 7　死胡同尽头的人影：无灯走廊内 6.4 m 外的半透明剪影*

完整图文说明（含每张截图的光照条件与设计意图）见 [`docs/上机报告.docx`](docs/上机报告.docx)。

复现截图：

```
BackroomsDemo.exe --seed 20261128 --tour 0    # 图 1（0~6 依次对应图 1~7 的前七个机位）
BackroomsDemo.exe --seed 20261128 --view 8.8 18.4 90 0   # 图 6 的机位
```