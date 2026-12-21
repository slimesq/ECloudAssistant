# ECloudAssistant OpenGL 零基础学习讲义

**一帧 1920 × 1080 的视频有两百多万个像素，为什么播放器只定义了 4 个顶点？**

四个顶点只标出视频的四个角。OpenGL 用两个三角形铺满这块区域，再为内部各处计算颜色。播放下一帧时，四个角可以保持不动，只更新图像内容。

沿用[阶段八](阶段08_拉流解码与画面声音输出学习讲义.md#queued-repaint)的场景。虚拟机 B 发来一帧桌面画面，宿主机 A 在播放器里显示它。假设画面上有个红色按钮，我们跟着两个点读源码。

- 跟着**顶点 2**，从 C++ 数组出发，看视频左上角怎样对齐。
- 跟着**按钮里的点 P**，看看播放器怎样给顶点之间的位置着色，再把鼠标对准按钮。假设 P 距左边 25%、距上边 20%。

打开 [OpenGLRender.cpp](../Puller/Render/OpenGLRender.cpp)、[vertex.vsh](../UI/brown/vertex.vsh) 和 [fragment.fsh](../UI/brown/fragment.fsh) 就能跟读。末尾的[纸上练习](#exercises)无需运行程序，[双端调试](#debug-render)选做。

| 顺序 | 学习内容 | 对照源码要能回答的问题 | 小时 |
| --- | --- | --- | ---: |
| 01 | [CPU、GPU 与渲染管线](#one-frame) | 哪一行发出绘制命令？ | 0.5 |
| 02 | [Qt 与 OpenGL 的生命周期](#qt-paint) | 收到帧就会立刻绘制吗？ | 0.5 |
| 03 | [顶点、三角形与坐标](#corners) | 为什么四个角要用六个索引？ | 1 |
| 04 | [GLSL 与两份着色器](#glsl) | 两个 `main()` 在什么时候运行？ | 1 |
| 05 | [状态与绑定](#binding) | 没传对象编号，函数怎么知道该操作谁？ | 1 |
| 06 | [VAO、VBO、EBO](#buffers) | 哪个对象保存数据，哪个记录读取规则？ | 1 |
| 07 | [顶点属性与内存布局](#attributes) | 怎样从 80 字节里找到顶点 2？ | 1 |
| 08 | [纹理、纹理单元与采样器](#textures) | 为什么 C++ 在两个地方都写了 0？ | 1 |
| 09 | [创建和更新 YUV420P 纹理](#upload) | 如何找到图像的下一行？ | 1 |
| 10 | [光栅化、插值与颜色换算](#interpolation) | 只给出四个角，怎样算出 P 的颜色？ | 1 |
| 11 | [视口、比例与鼠标坐标](#viewport) | 光标移到黑边会发送位置吗？ | 0.5 |
| 12 | [串读源码、释放资源与练习](#practice) | 怎样验证播放器确实画出了新帧？ | 1 |
| **合计** | **含源码阅读与练习** | [已计入项目学习规划](项目学习规划.md#foundation-budget) | **10.5** |

<a id="one-frame"></a>

## 1. 一帧画面从哪里来，怎样出现在窗口里

视频由一张张连续显示的图像组成，每张图像叫作**一帧**。在 A 上，FFmpeg 解码后，项目把图像转换成 `YUV420P` 格式。可以先把它看成三张图。Y 记录明暗，U 和 V 一起记录颜色信息。

先在 `OpenGLRender::paintGL()` 里找到这行代码。

```cpp
glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
```

要理解这一行，先分清谁在做什么。

| 名称 | 在播放器中的分工 |
| --- | --- |
| CPU（中央处理器） | 运行 Qt 和 C++ 代码，准备顶点和图像数据，发出绘制命令 |
| OpenGL | 一套绘图接口。C++ 通过它描述要用的数据、处理方式和绘制区域 |
| GPU（图形处理器） | 执行图形计算，包括处理顶点和计算画面各处的颜色 |

项目用 GLSL 语言编写了两段**着色器**，分别处理顶点和计算颜色。着色器可以按坐标从**纹理**里读取图像数据，这个过程叫作**采样**。这里 Y、U、V 各用一张纹理。

四个角叫作**顶点**。给它们编上号，就能用一串编号指定每个三角形要用哪三个角。这些编号叫作**索引**。

从输入数据到输出颜色的处理过程叫作**渲染管线**。沿箭头看，顶点数据和图像数据在哪里汇合？

```text
四个顶点和六个索引                         一帧 YUV420P
        ↓                                        ↓
顶点着色器 vertex.vsh                      Y、U、V 三张纹理
计算角的位置，传出取图坐标                       │
        ↓                                        │
按索引组成两个三角形                             │
计算覆盖范围和内部各处的取图坐标                 │
        ↓                                        ↓
片段着色器 fragment.fsh  ←─────── 按取图坐标读取三个值
换算成红、绿、蓝
        ↓
Qt 将绘制结果合成到窗口
```

三角形覆盖范围内等待着色的位置叫作**片段**。两路数据在片段着色器里汇合。顶点决定从哪里取色，纹理提供那里的图像数据。

<a id="qt-paint"></a>

## 2. Qt 在什么时候调用 OpenGL

[PullerWgt](../Puller/UI/PullerWgt.cpp) 把 [AVPlayer](../Puller/UI/AVPlayer.h) 放在播放窗口中央。`AVPlayer` 继承 [OpenGLRender](../Puller/Render/OpenGLRender.h)，后者继承 Qt 的 `QOpenGLWidget`，通过 `QOpenGLFunctions_3_3_Core` 调用 OpenGL 函数。

### 2.1 从打开播放器到销毁控件

**OpenGL 上下文**保存当前选中的着色器程序、缓冲区等绘制状态。Qt 调用控件的 `initializeGL()`、`resizeGL()` 和 `paintGL()` 时，已为当前线程选好上下文。这三个函数在头文件中都标有 `override`。

```text
创建控件     OpenGLRender()    请求 OpenGL 3.3 核心模式，准备加载动画
                  ↓
首次绘制前   initializeGL()    准备着色器程序、顶点和索引

使用期间     收到帧 → Repaint() → 保存帧 → update() ──┐
             改尺寸 → resizeGL() → 更新画面矩形 ──────┤
             窗口需要重新显示 ────────────────────────┘
                            ↓ Qt 处理重绘请求
                         paintGL()
                            ├─ 清屏，有新帧就上传
                            ├─ 资源齐备时设置视口、绑定资源、绘制
                            └─ 解除绑定，保留资源供下次使用

销毁控件     ~OpenGLRender()   检查上下文，释放资源
```

大写的 `Repaint(frame)` 是项目定义的收帧函数。Qt 可以在首帧到来前调用 `paintGL()`。这时还没有视频纹理，程序清屏后就返回，加载层仍在。[Qt 绘制流程](https://doc.qt.io/qt-6/qopenglwidget.html)

<a id="frame-handoff"></a>

### 2.2 收到两帧，为什么可能只画一次

在 [AVPlayer::Init()](../Puller/UI/AVPlayer.cpp) 注册的槽函数中找到 `Repaint(std::move(frame))`。进入 `OpenGLRender::Repaint()`，它检查帧的宽高，移除加载层，最后执行两行。

```cpp
pendingFrame_ = std::move(frame);
update();
```

`pendingFrame_` 只能保存一个待绘帧。`update()` 请求 Qt 稍后重绘，多次请求可能合并。真正取走帧的是 `paintGL()` 里的这段代码。

```cpp
if (pendingFrame_)
{
    repaintTexYUV420P(std::move(pendingFrame_));
}
```

假设着色器程序可用，GUI 在重绘前先后收到 F、G 两帧。沿着两列状态往下读。

```text
GUI 线程执行的操作               pendingFrame_      纹理中的画面
Repaint(F)  保存 F                  F                尚未上传
Repaint(G)  用 G 替换 F             G                尚未上传
paintGL()   取走 G，上传成功        空               G
窗口缩放后再调用 paintGL()          空               仍是 G
```

F 被 G 替换，没能显示。G 被取走后，`pendingFrame_` 为空，渲染器仍能用纹理重画 G。帧在进入 GUI 前也可能被替换，见[阶段八第 5.1 节](阶段08_拉流解码与画面声音输出学习讲义.md#queued-repaint)。

<a id="corners"></a>

## 3. 四个顶点怎样拼成一个视频矩形

### 3.1 一个角要回答两个问题

`OpenGLRender.cpp` 开头的 `vertices` 是一维数组。每五个数描述一个顶点，编号从 0 开始。

```text
         ┌── 位置 ──┐   ┌ 取图坐标 ┐
          x    y    z      u    v
顶点 0    1    1    0      1    1
顶点 1    1   -1    0      1    0
顶点 2   -1   -1    0      0    0
顶点 3   -1    1    0      0    1
```

- **画到哪里？** `(x, y, z)` 给出位置。四个角的 `z` 都是 0，视频在同一平面上。
- **从哪里取图？** `(u, v)` 是纹理坐标。`u` 从 0 到 1 对应从左到右。按本项目上传数据的顺序，`v = 0` 对应视频首行，`v = 1` 对应末行。

小写 `u、v` 表示位置，大写 `U、V` 表示两张色度图。两张图可以使用同一对取图坐标。

### 3.2 为什么要把 y 取反

在本项目的绘制区域内，左边对应 `x = -1`，右边对应 `x = +1`，上边对应 `y = +1`，下边对应 `y = -1`。下图对比直接使用数组中的位置与实际着色器的结果。数字是顶点编号。

```text
       假设直接使用 y                    项目使用 -y
       x=-1       x=+1                   x=-1       x=+1
y=+1    3 ┌───────┐ 0  末行       y=+1    2 ┌───────┐ 1  首行
          │       │                         │       │
y=-1    2 └───────┘ 1  首行       y=-1    3 └───────┘ 0  末行
```

看左边一列的顶点 2 和 3。两者交换上下位置，各自携带的纹理坐标保持不变。这样，取视频首行的顶点 2 就到了左上角。

### 3.3 四个角够了，为什么还要六个索引

点、线、三角形这类基本绘制单元叫作**图元**。项目使用的 OpenGL 3.3 核心模式没有矩形图元。`GL_TRIANGLES` 表示每三个索引组成一个独立三角形。每个索引选中一个完整的顶点，包含位置和纹理坐标。

```text
  2 (0,0) ┌───────────────────────────┐ 1 (1,0)
          │                       ╱   │
          │      1, 2, 3      ╱       │
          │               ╱           │
          │           ╱               │
          │       ╱      0, 1, 3      │
          │   ╱                       │
  3 (0,1) └───────────────────────────┘ 0 (1,1)
```

`indices[]` 的前一组 `0, 1, 3` 画右下半块，后一组 `1, 2, 3` 画左上半块。两组共用顶点 1 和 3，所以只存四个顶点就能画出两个三角形。图中括号里的数是纹理坐标。

<a id="glsl"></a>

## 4. 怎样读懂两个着色器的 main()

### 4.1 先读顶点着色器

下面是 [vertex.vsh](../UI/brown/vertex.vsh) 去掉注释后的代码。

```glsl
#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aTexCoord;
out vec2 TexCoord;

void main()
{
    gl_Position = vec4(aPos.x, -aPos.y, aPos.z, 1.0);
    TexCoord = aTexCoord;
}
```

| 写法 | 在这里的意思 |
| --- | --- |
| `#version 330 core` | 使用 GLSL 3.30 核心模式 |
| `vec2`、`vec3`、`vec4` | 分别把 2、3、4 个浮点数组成一个向量。`aPos.y` 取第二个分量 |
| `layout(location = 0) in vec3 aPos` | 声明位置输入，属性编号为 0，每个顶点提供 3 个数 |
| `layout(location = 1) in vec2 aTexCoord` | 声明纹理坐标输入，属性编号为 1，每个顶点提供 2 个数 |
| `out vec2 TexCoord` | 声明本阶段要输出的纹理坐标 |
| `void main()` | 当前着色阶段的入口。函数本身没有返回值，结果写入输出变量 |

**顶点属性**是一个顶点携带的一项数据。这里有位置和纹理坐标两项。`location` 标识属性，每个顶点都有属性 0 和属性 1。

### 4.2 把顶点 2 的数值代进去

```text
aPos      = (-1, -1, 0) → gl_Position = (-1, +1, 0, 1) → 画面左上角
aTexCoord = ( 0,  0)    → TexCoord    = ( 0,  0)       → 视频左上角
```

`gl_Position` 是内置的位置输出，四个分量依次为 `(x, y, z, w)`。OpenGL 后续将前三个分量分别除以 `w`，得到**标准化设备坐标**。这里 `w = 1`，所以除完仍是 `(-1, 1, 0)`，正好对应第 3 节右图中的顶点 2。

### 4.3 两个文件怎样交换数据

打开 [fragment.fsh](../UI/brown/fragment.fsh)，先看两条声明。

```glsl
in  vec2 TexCoord;
out vec4 fragColor;
```

`vertex.vsh` 用 `out` 写出每个角的 `TexCoord`。OpenGL 根据三角形内部的位置算出中间值，`fragment.fsh` 用同名、同类型的 `in` 接收它。这一步叫**插值**。片段着色器再将红、绿、蓝和不透明度写入 `fragColor`。

在这两份 GLSL 3.30 着色器中，若只改一边的 `TexCoord` 名字，链接时就无法匹配这个正在使用的输入。`location = 0、1` 只给顶点着色器的两个输入编号。

### 4.4 C++ 和 GLSL 的 main() 有什么区别

| 对比项 | C++ 应用程序 | GLSL 着色器 |
| --- | --- | --- |
| 入口 | [main.cpp](../main.cpp) 中的 `main` 启动应用 | 两份着色器各有一个 `void main()`，绘制时分别处理顶点和片段 |
| 从哪里取值 | 普通函数常从参数列表接收数据 | `main()` 没有形参，通过 `in` 读取当前顶点或片段的输入 |
| 结果交给谁 | 函数可通过 `return` 把值交给调用者 | 把结果写入 `gl_Position`、`TexCoord` 或 `fragColor` 等输出变量 |

在 [OpenGLRender.cpp](../Puller/Render/OpenGLRender.cpp) 里按时间顺序追踪 `initializeGL()` 和 `paintGL()`。

1. **编译。** 两次 `addShaderFromSourceFile()` 从 [res.qrc](../res.qrc) 列出的 Qt 资源中读取并编译两份着色器。`:/` 是资源路径的开头。
2. **链接。** `link()` 检查两个阶段的接口并生成程序。此时已知 `aPos` 需要三个数，还没有读入顶点 2。
3. **选中程序。** `program_->bind()` 指定接下来要设置参数或用于绘制的程序。
4. **绘制。** C++ 发出 `glDrawElements` 命令，图形管线调用着色器入口。处理顶点 2 时，`aPos` 才取得 `(-1, -1, 0)`。

<a id="binding"></a>

## 5. OpenGL 怎样记住当前的设置

### 5.1 先找设置，再找使用它的命令

在 `OpenGLRender.cpp` 中搜索 `glClear`，对照下面两行。

| 位置 | 项目代码 | 作用 |
| --- | --- | --- |
| `initializeGL()` 末尾 | `glClearColor(0.0f, 0.0f, 0.0f, 1.0f);` | 将清屏颜色设为不透明的黑色 |
| `paintGL()` 开头 | `glClear(GL_COLOR_BUFFER_BIT);` | 用当前清屏颜色清空颜色缓冲区 |

`glClear` 没有颜色参数，它读取上下文中当前的清屏颜色。像这样能被后续命令读取的设置称为**状态**。

### 5.2 绑定到底改变了什么

OpenGL 在**缓冲区**里存放顶点等数据。把某个缓冲区选给后续命令使用，就叫作**绑定**。选到哪里由绑定目标指定。先看项目中的 `GL_ARRAY_BUFFER`。

```text
glGenBuffers(1, &VBO)             申请 1 个编号，写入变量 VBO
           ↓
glBindBuffer(GL_ARRAY_BUFFER, VBO)
           ↓
当前上下文的 GL_ARRAY_BUFFER ─────────→ VBO 指定的缓冲区
                                              ↑
glBufferData(GL_ARRAY_BUFFER, ...) ──── 写入顶点数据
```

在同一个上下文里，`GL_ARRAY_BUFFER` 同一时刻只选中一个缓冲区。把窗口划分成多个绘制区域也不会增加绑定位置。要判断 `glBufferData(GL_ARRAY_BUFFER, ...)` 往哪里写，先看此时这个目标选中了谁。

其他代码也能改变上下文的状态。项目在每次绘制前都会重新选中程序、纹理和顶点数组。

<a id="buffers"></a>

## 6. VAO、VBO 和 EBO 各保存什么

本项目里 `GLfloat` 和 `GLuint` 都占 4 字节。每个顶点包含 5 个 `GLfloat`，占 `5 × 4 = 20` 字节。每个索引只需一个 `GLuint`，占 4 字节。

| 对象 | 全称 | 在播放器里保存什么 |
| --- | --- | --- |
| VBO | Vertex Buffer Object，顶点缓冲区对象 | `vertices` 的数据，4 个顶点共 `4 × 20 = 80` 字节 |
| EBO | Element Buffer Object，索引缓冲区对象 | `indices` 的数据，6 个索引共 `6 × 4 = 24` 字节 |
| VAO | Vertex Array Object，顶点数组对象 | 每项属性的数据来源、读取方式、启用状态和索引缓冲区的绑定 |

[OpenGLRender.h](../Puller/Render/OpenGLRender.h) 中的 `VBO`、`EBO` 和 `VAO` 三个变量都只保存**对象编号**。所以 `sizeof(VBO)` 是编号的大小，要上传顶点数据得写 `sizeof(vertices)`。

### 6.1 刚绑定了 EBO，为什么还能往 VBO 里写

```cpp
glGenVertexArrays(1, &VAO);
glBindVertexArray(VAO);

glGenBuffers(1, &VBO);
glBindBuffer(GL_ARRAY_BUFFER, VBO);

glGenBuffers(1, &EBO);
glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);

glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
```

两次 `glBindBuffer` 操作的是不同的绑定目标。第一个 `glBufferData` 沿 `GL_ARRAY_BUFFER` 找到 VBO，第二个沿 `GL_ELEMENT_ARRAY_BUFFER` 找到 EBO。`GL_STATIC_DRAW` 提示这批数据通常只写一次、绘制多次。

### 6.2 解绑之后，VAO 还记得什么

沿 `initializeGL()` 往下读。左边跟踪当前选中的对象，右边看项目创建的 VAO 保留了哪些引用。

```text
                                  上下文当前的绑定           VAO 保存的引用
执行完这一步                      当前 VAO  GL_ARRAY_BUFFER  属性 0  属性 1  索引
─────────────────────────────────────────────────────────────────────────────────
glBindVertexArray(VAO)            VAO       保持原值         空      空      空
glBindBuffer(..., VBO)            VAO       VBO              空      空      空
glBindBuffer(..., EBO)            VAO       VBO              空      空      EBO
配置并启用属性 0                  VAO       VBO              VBO     空      EBO
配置并启用属性 1                  VAO       VBO              VBO     VBO     EBO
glBindBuffer(GL_ARRAY_BUFFER, 0)  VAO       无               VBO     VBO     EBO
glBindVertexArray(0)              无        无               VBO     VBO     EBO
```

- **VBO 在配置属性时被记住。** `glVertexAttribPointer` 把当时选中的 VBO 和读取规则记入当前 VAO。`glEnableVertexAttribArray` 再启用该属性。之后解除 `GL_ARRAY_BUFFER` 绑定，两项属性仍引用原来的 VBO。
- **EBO 在绑定时就被记住。** `GL_ELEMENT_ARRAY_BUFFER` 的绑定直接属于当前 VAO。在这个 VAO 仍被选中时解绑 EBO，会清掉它的索引来源。[OpenGL 3.3 缓冲区与顶点数组](https://registry.khronos.org/OpenGL/specs/gl/glspec33.core.pdf#page=63)

绘制时重新执行 `glBindVertexArray(VAO)`，两项属性和索引来源就都能用了。

**每次绘制都需要这三个对象吗？** 本项目用 EBO 让两个三角形共用顶点。若按绘制顺序存好六个顶点，可以改用 `glDrawArrays()` 顺序读取，省去 EBO。

<a id="attributes"></a>

## 7. 怎样从 80 个字节里读出一个顶点

### 7.1 先把 C++ 变量和 GLSL 输入对上

`initializeGL()` 在程序链接成功后查询属性编号。

```cpp
GLuint posAttr = GLuint(program_->attributeLocation("aPos"));
GLuint texCoord = GLuint(program_->attributeLocation("aTexCoord"));
```

| C++ 变量 | 查到的编号 | 对应 `vertex.vsh` 的输入 | 顶点 2 的值 |
| --- | --- | --- | --- |
| `posAttr` | 0 | `in vec3 aPos` | `(-1, -1, 0)` |
| `texCoord` | 1 | `in vec2 aTexCoord` | `(0, 0)` |

注意大小写。C++ 的 `texCoord` 是整数编号 1。GLSL 的 `aTexCoord` 接收两个浮点数，`TexCoord` 则是向下一阶段传递的那对坐标。

### 7.2 两次 glVertexAttribPointer 分别设置什么

在 `initializeGL()` 里找下面两组调用。为便于对照，这里省略注释并调整了换行。

```cpp
glVertexAttribPointer(posAttr, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(GLfloat), nullptr);
glEnableVertexAttribArray(posAttr);

glVertexAttribPointer(texCoord, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(GLfloat),
                      reinterpret_cast<GLvoid const*>(3 * sizeof(GLfloat)));
glEnableVertexAttribArray(texCoord);
```

把 VBO 的开头放大看，下图标出每个分量相对缓冲区起点的**字节偏移**。

```text
           顶点 0                    顶点 1                    顶点 2
字段       x   y   z   u   v         x   y   z   u   v         x   y   z   u   v
偏移       0   4   8  12  16        20  24  28  32  36        40  44  48  52  56
          └─ aPos ─┘ └─ UV ─┘
```

| 第几个参数 | 含义 | `aPos` | `aTexCoord` |
| --- | --- | --- | --- |
| 1 | 设置哪项属性 | 0 | 1 |
| 2 | 每次连续读几个分量 | 3 | 2 |
| 3 | 每个分量的类型 | `GL_FLOAT` | `GL_FLOAT` |
| 4 | 整数转浮点时是否归一化 | `GL_FALSE`，这里原本就是浮点数 | 同左 |
| 5 | 步长，走到下一个顶点的同一属性要跨多少字节 | 20 | 20 |
| 6 | 第一个顶点的这项属性从哪里开始 | `nullptr` 表示偏移 0 | 跳过 x、y、z，偏移 12 字节 |

最后一个参数的接口类型是指针，绑定 VBO 时按字节偏移解释。`reinterpret_cast` 将偏移量 12 写成接口要求的类型。`glEnableVertexAttribArray` 启用对应的属性，让绘制时按这套规则从缓冲区取值。

### 7.3 顺着第 5 个索引找顶点 2

在 `paintGL()` 里，绑定 VAO 后，项目调用 `glDrawElements()` 按索引绘制视频矩形。

```cpp
glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
```

| 第几个参数 | 参数名 | 本项目传入的值 | 含义 |
| --- | --- | --- | --- |
| 1 | `mode` | `GL_TRIANGLES` | 每 3 个索引组成一个独立的三角形 |
| 2 | `count` | `6` | 从 EBO 读取 6 个索引，用 4 个不同的顶点画出 2 个三角形 |
| 3 | `type` | `GL_UNSIGNED_INT` | 每个索引是一个 4 字节的无符号整数，与 `indices[]` 的元素类型 `GLuint` 对应 |
| 4 | `indices` | `nullptr` | 第一个索引相对于 EBO 起点的字节偏移量，这里从偏移 0 开始读 |

以第 5 个索引为例，先从 EBO 读出顶点编号，再按第 7.2 节配置的规则去 VBO 读取位置和纹理坐标。

```text
EBO 字节偏移       0    4    8   12   16   20
存放的顶点编号     0    1    3    1    2    3
                                       ↓
第 5 个索引在偏移 4 × 4 = 16 处，读到顶点编号 2
    ├─ 属性 0 → VBO 偏移 2 × 20 +  0 = 40 → 读 3 个数 → (-1, -1, 0)
    └─ 属性 1 → VBO 偏移 2 × 20 + 12 = 52 → 读 2 个数 → ( 0,  0)
```

这就是[第 4 节](#glsl)中 `aPos` 和 `aTexCoord` 的来源。两个函数的最后一个参数都能写 `nullptr`，但 `glDrawElements` 的起点在 **EBO**，`glVertexAttribPointer` 的起点在 **VBO**。

<a id="textures"></a>

## 8. 纹理、纹理单元和采样器怎样配合

### 8.1 为什么 setUniformValue 和 bind 都要写 0

看 [fragment.fsh](../UI/brown/fragment.fsh) 中的 `uniform sampler2D tex_y;`。`uniform` 表示这个设置在同一次绘制中由所有片段共用，`sampler2D` 是二维纹理采样器类型，`tex_y` 是变量名。

| 谁在设置 | 项目代码 | 记住了什么 |
| --- | --- | --- |
| `initializeGL()` | `program_->setUniformValue("tex_y", 0);` | 程序中的采样器 `tex_y` 使用 0 号纹理单元 |
| `paintGL()` | `texY_->bind(0);` | 当前上下文的 0 号单元绑定了保存 Y 数据的二维纹理 |

**纹理单元**是带编号的绑定位置。沿着箭头从着色器查到实际图像，就能看出两个 0 为什么要对应。

```text
采样器变量      纹理单元       纹理对象       内容来源
tex_y ─────────→ 0 ─────────→ texY_ ←──── frame->data[0]  亮度
tex_u ─────────→ 1 ─────────→ texU_ ←──── frame->data[1]  蓝色色差
tex_v ─────────→ 2 ─────────→ texV_ ←──── frame->data[2]  红色色差
```

以 P 为例，`texture(tex_y, TexCoord).r` 先通过 `tex_y` 找到单元 0 上的 `texY_`，再用 `TexCoord = (0.25, 0.20)` 确定取图位置，最后用 `.r` 取出亮度值。相邻片段共用同一个采样器，取图位置可以不同。[OpenGL 3.3 采样器规则](https://registry.khronos.org/OpenGL/specs/gl/glspec33.core.pdf#page=89)

### 8.2 同样是 0 或 1，怎样分辨含义

| 在哪里看到 | 数字的含义 |
| --- | --- |
| `glGenBuffers(1, &VBO)` | 数量，申请 1 个编号 |
| `indices[0] = 0` | 第一个索引选取顶点 0 |
| `layout(location = 0)` | 顶点属性 0，对应 `aPos` |
| `setUniformValue("tex_y", 0)` | 纹理单元 0，和 `texY_->bind(0)` 配对 |
| `glBindBuffer(GL_ARRAY_BUFFER, 0)` | 解除这个目标上的缓冲区绑定 |

<a id="upload"></a>

## 9. 怎样把一帧 YUV420P 上传到三张纹理

### 9.1 先看图像尺寸，再看何时分配空间

[H264_Decoder.cpp](../Codec/H264_Decoder.cpp) 把转换器的输出格式设为 `AV_PIX_FMT_YUV420P`。一帧里的 Y、U、V 分开存放，每张分量图叫一个**平面**。每个 2 × 2 亮度区域共用一对色度采样值。

看 `initTexYUV420P()` 如何计算 U、V 的尺寸。整数除法前先加 1，奇数尺寸就能向上取整。

```cpp
int const chromaWidth{(frame->width + 1) / 2};
int const chromaHeight{(frame->height + 1) / 2};
this->texY_ = createTexture(frame->width, frame->height);
this->texU_ = createTexture(chromaWidth, chromaHeight);
this->texV_ = createTexture(chromaWidth, chromaHeight);
```

对于 1920 × 1080 的帧，Y 是 1920 × 1080，U、V 各为 960 × 540。`createTexture` 为每张纹理执行以下设置。

| 调用 | 作用 |
| --- | --- |
| `setSize`、`setFormat` | 指定宽高和内部存储格式。`R8_UNorm` 表示每个纹理采样点用一个 8 位无符号值保存，采样时映射到 0～1 |
| `setMinMagFilters` | 放大和缩小都用 `Linear`，取色时可在邻近采样值之间插值 |
| `setWrapMode` | `ClampToEdge` 把边界外的采样限制在图像边缘 |
| `allocateStorage` | 按指定尺寸和格式分配存储，图像内容稍后由 `setData` 写入 |

`repaintTexYUV420P()` 比较帧尺寸和 `m_size`。首帧到达或尺寸改变时，渲染器分配纹理并更新显示矩形。同尺寸的新帧只更新内容。转换器能否跟着分辨率变化，见[阶段八第 4.3 节](阶段08_拉流解码与画面声音输出学习讲义.md#convert-output)。[Qt 纹理接口](https://doc.qt.io/qt-6/qopengltexture.html)

<a id="row-stride"></a>

### 9.2 上传时，下一行从哪里开始

在 `repaintTexYUV420P()` 里，先读 Y 平面的这几行，U、V 也使用各自的指针和行步长。

```cpp
options_.setRowLength(frame->linesize[0]);
texY_->setData(QOpenGLTexture::Red,
               QOpenGLTexture::UInt8,
               static_cast<void const*>(frame->data[0]),
               &options_);
```

假设一行只有 5 个有效采样值，内存里每行还带有 3 个填充字节。

```text
字节偏移       0   1   2   3   4   5   6   7
第一行        Y0  Y1  Y2  Y3  Y4   ·   ·   ·
字节偏移       8   9  10  11  12  13  14  15
第二行        Y5  Y6  Y7  Y8  Y9   ·   ·   ·
```

`setRowLength()` 按像素计数，`linesize[0]` 按字节计数。本例用 `Red`、`UInt8` 上传单通道图像，每个位置正好 1 字节，因此可以直接传入这个正的行跨度。

| 同样是 5 个有效值 | `linesize[0]` | 第二行从哪里开始 |
| --- | --- | --- |
| 行尾有 3 字节填充 | 8 | 读完前 5 个值，跳过填充，从偏移 8 开始 |
| 行尾没有填充 | 5 | 从偏移 5 开始。若沿用默认的 4 字节对齐，会错从偏移 8 开始 |

`initializeGL()` 里的 `options_.setAlignment(1)` 允许行首按 1 字节对齐。这样两种情况下都能按实际行跨度换行。[Qt 纹理上传参数](https://doc.qt.io/qt-6/qopenglpixeltransferoptions.html)

<a id="interpolation"></a>

## 10. 从三角形内部的一点算出红色

### 10.1 没有为 P 单独存顶点，怎样得到它的坐标

OpenGL 找出三角形覆盖的位置并生成片段，这一步叫**光栅化**。再根据三个顶点的取图坐标，为内部位置算出 `TexCoord`，这一步叫**插值**。

把[第 3 节](#corners)的左上三角形单独拿出来。标在三个顶点旁的是取图坐标。沿上边从顶点 2 走向 1，只有 u 增大。沿左边从顶点 2 走向 3，只有 v 增大。

```text
                       u=0.25          u 增大 →
          2 (0,0) ┌───────┬───────────────────────┐ 1 (1,0)
                  │       ⋮                    ╱
          v=0.20  ├╌╌╌╌╌╌╌P                 ╱
                  │                     ╱
          v 增大  │                  ╱
             ↓    │               ╱
                  │            ╱
                  │         ╱
                  │     ╱
                  │  ╱
          3 (0,1) └
```

从顶点 2 向右走画面宽度的 25%，再向下走高度的 20%，就到了 P。四个顶点的 `w` 都是 1，纹理又正好铺满矩形，所以可以直接按这两个比例得到 `TexCoord = (0.25, 0.20)`。

| 图像 | 横向位置 | 纵向位置 |
| --- | --- | --- |
| Y 图 | `1920 × 0.25 = 480` | `1080 × 0.20 = 216` |
| U、V 图 | `960 × 0.25 = 240` | `540 × 0.20 = 108` |

表中数字是从图像边界量起的连续位置。**坐标插值**决定去哪里取样。到了这个位置，纹理的 **`Linear` 过滤**还可能把相邻采样值按距离加权，算出要返回的值。

<a id="color"></a>

### 10.2 为什么三个分量都取 .r

[fragment.fsh](../UI/brown/fragment.fsh) 的三张纹理都只有 R 通道保存了图像数据。`.r` 取采样结果的第一个分量，所以三次读到的分别是 Y、U、V。此时还没有算出红色。

```glsl
vec3 yuv = vec3(texture(tex_y, TexCoord).r,
                texture(tex_u, TexCoord).r,
                texture(tex_v, TexCoord).r);
```

假设 P 落在按钮内部的一块纯色区域，三个平面在这里的值分别为 `81、90、240`。着色器读到的就是 `(81, 90, 240) / 255`。

### 10.3 先读懂矩阵乘法

把三个分量排成一列，就得到列向量。矩阵的每一行负责算一个输出分量。**取一行，和右边一列对应相乘，再把三个乘积相加。**

```text
    输出             换算系数                     输入
    ⎡ R ⎤   ⎡ 1.164383    0          1.596027 ⎤   ⎡ ΔY ⎤
    ⎢ G ⎥ = ⎢ 1.164383   -0.391762  -0.812968 ⎥ × ⎢ ΔU ⎥
    ⎣ B ⎦   ⎣ 1.164383    2.017232   0        ⎦   ⎣ ΔV ⎦
```

`ΔY、ΔU、ΔV` 是扣除偏移量后的三个分量。以第一行为例，`R = 1.164383 × ΔY + 0 × ΔU + 1.596027 × ΔV`。中间的系数为 0，说明 U 不参与红色分量的计算。

### 10.4 把按钮颜色代入 fragment.fsh

BT.601 是一项数字电视标准，其中规定了颜色的换算方法。项目的着色器按 8 位有限范围还原颜色。Y 用 16 表示黑、235 表示白，U 和 V 都用 128 表示中性。为了和纹理的采样范围一致，偏移量也要除以 255。[ITU-R BT.601](https://www.itu.int/rec/R-REC-BT.601/en) · [YUV 与 RGB 的换算](https://learn.microsoft.com/en-us/windows/win32/medfound/recommended-8-bit-yuv-formats-for-video-rendering)

```glsl
yuv -= vec3(16.0, 128.0, 128.0) / 255.0;
```

按钮上的点减完偏移量后得到 `(65, -38, 112) / 255`。这里 U 为负，表示该分量低于中性值。

这里的 `mat3` 表示 3 × 3 矩阵。GLSL 按列填入九个数。源码第一行的三个 `1.164383` 正好是上图的第一列，表示 Y 对红、绿、蓝的贡献。后两行分别对应 U、V。

```glsl
vec3 rgb = mat3(1.164383,  1.164383, 1.164383,
                0.0,      -0.391762, 2.017232,
                1.596027, -0.812968, 0.0) * yuv;
fragColor = vec4(rgb, 1.0);
```

按上图的行顺序代入按钮的三个分量。

```text
R = (1.164383 × 65                    + 1.596027 × 112) / 255 ≈  0.998
G = (1.164383 × 65 - 0.391762 × (-38) - 0.812968 × 112) / 255 ≈ -0.002
B = (1.164383 × 65 + 2.017232 × (-38)                 ) / 255 ≈ -0.004
```

把结果限制在 0～1 后，红色接近 1，绿色和蓝色为 0。`vec4(rgb, 1.0)` 把不透明度设为 1，P 就显示为接近纯红的颜色。

<a id="viewport"></a>

## 11. 画面有黑边时，鼠标怎样对准按钮

### 11.1 先在 Qt 控件里找视频矩形

[PullerWgt.cpp](../Puller/UI/PullerWgt.cpp) 中的 `resize(800, 500)` 设置播放窗口的初始大小。`UpdateVideoRect()` 实际使用的是播放控件的 `size()`。它把 `m_size` 记录的帧尺寸按 `Qt::KeepAspectRatio` 等比缩放，再把结果居中。

假设视频为 1920 × 1080。下面两种控件都能把画面宽度缩到 800，画面高度都是 `800 × 1080 / 1920 = 450`。`m_rect` 依次记录左上角的 x、y 和画面的宽、高。

| 控件逻辑尺寸 | 上下各留多少 | `m_rect` | 按钮里的 P 在控件中的位置 |
| --- | --- | --- | --- |
| 800 × 500 | `(500 - 450) / 2 = 25` | `(0, 25, 800, 450)` | `(200, 115)` |
| 800 × 600 | `(600 - 450) / 2 = 75` | `(0, 75, 800, 450)` | `(200, 165)` |

下图沿用[阶段五第 8.4 节](阶段05_信令状态与远程输入学习讲义.md)的 800 × 600 示例。

```text
(0,0)    ┌───────────────────────────────────┐
         │             上黑边 75             │
(0,75)   ├───────────────────────────────────┤  视频顶边，v = 0
         │        ↓ 90                       │
         │← 200 → P                          │
         │                                   │
         │            800 × 450              │
         │                                   │
(0,525)  ├───────────────────────────────────┤  视频下边界，下黑边从此开始
         │             下黑边 75             │
         └───────────────────────────────────┘
```

**最后一行是 524 还是 525？** 视频占用的整数行是 75～524，共 450 行。`75 + 450 = 525` 是下边界。光标移到 `y = 525` 就已经在黑边里了。

### 11.2 同一个矩形，Qt 和 OpenGL 的原点不同

**帧缓冲区**保存绘制结果。**视口**指定将顶点坐标映射到帧缓冲区中的哪块区域。下面假设设备像素比为 2，即一个逻辑像素的宽度对应两个实际像素。

| 坐标用在哪里 | 原点与单位 | 本例结果 |
| --- | --- | --- |
| `m_rect` 和鼠标位置 | Qt 控件左上角，逻辑像素 | `(0, 75, 800, 450)` |
| `glViewport`，设备像素比为 2 | 帧缓冲区左下角，实际像素 | `(0, 150, 1600, 900)` |

```cpp
glViewport(left, qRound(height() * scale) - bottom, right - left, bottom - top);
```

代码把矩形边界分别乘以 `devicePixelRatioF()` 并取整。变量 `bottom` 取的是 `(m_rect.y() + m_rect.height()) × 2 = 1050`。这里要用下边界 525，不能用最后一行 524。从左下角量起的视口底边就是 `600 × 2 - 1050 = 150`。

`glViewport` 中的减法决定**矩形放在哪里**，`vertex.vsh` 中的 `-aPos.y` 决定**视频的首行朝哪边**。

### 11.3 从光标位置反推 P 的相对位置

`GetPosRatio()` 先用 `mapFromGlobal(QCursor::pos())` 将光标的全局位置转换为控件内的逻辑坐标，再减去 `m_rect` 的左上角。对照上面两种控件，试着把光标放到 P。

```text
800 × 500    (200 - 0, 115 - 25) = (200, 90)
800 × 600    (200 - 0, 165 - 75) = (200, 90)
相对位置     (200 / 800, 90 / 450) = (0.25, 0.20)
```

**绘图时**，OpenGL 从顶点插值得到取图坐标。**移动鼠标时**，C++ 根据光标和画面矩形算出比例。两边用的是同一块画面，所以都得到 25% 和 20%，无需读取颜色，也无需再乘设备像素比。

光标位于黑边时，`GetPosRatio()` 返回 `false`，[AVPlayer::mouseMoveEvent()](../Puller/UI/AVPlayer.cpp) 跳过这次移动消息。这个判断只针对移动，鼠标按下、释放和滚轮事件另行处理。

<a id="practice"></a>

## 12. 串读播放器源码与动手练习

### 12.1 从绘制命令反查资源

对照[第 2 节的生命周期图](#qt-paint)，在 [OpenGLRender.cpp](../Puller/Render/OpenGLRender.cpp) 里找到 `glDrawElements`。向上看本次绘制选中了哪些资源，再找它们的创建和释放位置。

| 资源 | 何时准备 | 每次绘制怎样使用 | 何时释放 |
| --- | --- | --- | --- |
| `program_` | `initializeGL` 编译并链接 | `bind()` 选中，绘制后 `release()` | 析构时 `delete program_` |
| VAO、VBO、EBO | `initializeGL` 上传数据、配置属性 | 绑定 VAO 读取顶点和索引，绘制后绑定 0 | 析构时 `glDeleteBuffers`、`glDeleteVertexArrays` |
| Y、U、V 纹理 | 首帧上传时创建，同尺寸帧复用 | 有新帧就更新内容，绘制前绑定到三个单元，绘制后逐个解绑 | 尺寸变化或析构时调用 `freeTexYUV420P()` |

**解绑后还能复用对象。** 析构时，如果 `isValid()` 为假或 `program_` 为空，当前代码直接返回。通过检查后，`makeCurrent()` 选中控件的上下文，依次清理纹理、程序、缓冲区和 VAO，最后调用 `doneCurrent()`。

<a id="exercises"></a>

### 12.2 纸上练习

每题都从原始代码出发，只改变题目指定的一项。先写下预期结果和理由，再对照答案，无需改动项目。

1. **读索引。** `indices[2]` 选中了哪个顶点？从 VBO 的哪两个字节偏移开始读？这个角显示在哪里？
2. **改步长。** 只把 `aPos` 的步长从 20 字节改成 12 字节，顶点 1 的位置会读到哪三个数？
3. **少画一半。** 只把 `glDrawElements` 的第二个参数从 6 改为 3，画面的哪一半会变黑？
4. **解除绑定。** 执行完两次 `glVertexAttribPointer` 后，解除 `GL_ARRAY_BUFFER` 绑定会丢掉顶点来源吗？此时如果再解除当前 VAO 的 EBO 绑定呢？
5. **改采样器。** 三张纹理仍分别绑定到单元 0、1、2。如果三个采样器全都设为 0，按钮会变成灰色吗？
6. **交换色度。** 仅交换 `texU_->bind(1)` 和 `texV_->bind(2)` 的单元号，按钮的颜色和位置会怎样变化？
7. **去掉负号。** 把 `-aPos.y` 改为 `aPos.y`，按钮和黑边各会怎样变化？
8. **改变尺寸。** 控件变为 1000 × 450，视频仍为 1920 × 1080。左右各留多宽？没有新帧时还能显示原画面吗？

### 12.3 对照答案

1. `indices[2]` 的值为 3。位置从 `3 × 20 = 60` 字节开始，纹理坐标从 `60 + 12 = 72` 字节开始，对应左下角。[读取过程](#attributes)
2. 从偏移 12、16、20 读到顶点 0 的 u、v 和顶点 1 的 x，得到 `(1, 1, 1)`。顶点 1 和 0 在屏幕上重合，第一个三角形面积变为 0。
3. `0, 1, 3` 只画右下半块，左上半块显示清屏时的黑色。[三角形图](#corners)
4. 解除 `GL_ARRAY_BUFFER` 绑定后，属性仍引用 VBO。解除当前 VAO 的 EBO 绑定会清掉索引来源。[绑定过程](#buffers)
5. 三次都读到 Y，得到 `(81, 81, 81)`。扣除偏移量后为 `(65, -47, -47) / 255`。按[颜色矩阵](#color)换算，截取到 8 位显示范围并取整，RGB 约为 `(1, 132, 0)`，偏绿。若要显示灰度，可让 U、V 都取 128。
6. U、V 对调，RGB 约为 `(15, 63, 255)`，偏蓝。取图位置不变。[采样器与单元](#textures)
7. 视频上下颠倒，P 从距顶部 20% 变为距底部 20%。视口没变，黑边位置不变。
8. 画面宽 800，左右各留 `(1000 - 800) / 2 = 100`。`resizeGL()` 更新矩形，`paintGL()` 可以用已有纹理重画上一帧。

<a id="debug-render"></a>

### 12.4 双端调试（选做）

1. 按[阶段零第 5 节](阶段00_工程与构建基线学习讲义.md#build-debug)用当前源码构建 Debug 版。两份着色器通过 [res.qrc](../res.qrc) 编入程序，修改后要重新构建才能生效。
2. 按[阶段十第 2 节](阶段10_客户端与服务端接口对照学习讲义.md#session-setup)核对两端配置、启动 ENET，让 B 用 `345` 上线。
3. **先设断点，再启动 A。** 在 [SigConnection::doJoin()](../Net/SigConnection.cpp) 的 `if (reply->result == S_OK)` 和下表各处设断点。用调试器启动 A，用本机码 `346` 登录。首次命中 `doJoin` 时，核对 `type_ == CONTROLLED`、`code_` 为 `346`，再单步确认程序执行了 `state_ = IDLE`。
4. 停用 `doJoin` 断点，继续运行。在 A 的远程识别码框填 `345`，点击一次“开始远程”。下表按用途列出 [OpenGLRender.cpp](../Puller/Render/OpenGLRender.cpp) 的断点。`paintGL()` 可能先于 `Repaint()` 命中。

| 断点位置 | 观察什么 | 此时能确认什么 |
| --- | --- | --- |
| `initializeGL()` 的 `glGenVertexArrays` | `posAttr` 和 `texCoord` 应为 0 和 1 | 着色器已链接，属性编号已取得 |
| `Repaint()` 的 `pendingFrame_ = std::move(frame)` | 执行前看 `frame` 的宽、高和 `linesize[0]` | GUI 收到了一帧 |
| `paintGL()` 入口 | 先看 `program_`，再看 `pendingFrame_` | 程序为空会直接返回。待绘帧为空会跳过上传，首帧前也可能命中 |
| `repaintTexYUV420P()` 的第一处 `setRowLength` | `m_size`、`m_rect`、三个纹理指针 | 已取到新帧，尚未上传。单步走过三次 `setData()` |
| `paintGL()` 的 `glDrawElements` | `left`、`top`、`right`、`bottom`、`scale` 和 `VAO` | 到达绘制命令，执行后还要观察屏幕 |

确认收到新帧并走到绘制命令后，停用断点，继续运行。在 B 上拖动窗口，观察 A 的画面是否跟着变化。

若画面停住，同时启用 `paintGL()` 入口和第一处 `setRowLength` 的断点。

- `program_` 为空，先查[阶段十的初始化失败示例](阶段10_客户端与服务端接口对照学习讲义.md#black-screen)。
- `paintGL()` 反复执行而 `pendingFrame_` 一直为空，这几次重绘都没有新帧可传，回查[阶段八的帧交接](阶段08_拉流解码与画面声音输出学习讲义.md#queued-repaint)。
- 命中 `setRowLength`，继续跟踪同一次绘制，检查上传后是否走到 `glDrawElements`。

---

[返回阶段八 · 视频帧如何交给 GUI](阶段08_拉流解码与画面声音输出学习讲义.md#queued-repaint) · [返回项目学习规划](项目学习规划.md#foundation-budget)
