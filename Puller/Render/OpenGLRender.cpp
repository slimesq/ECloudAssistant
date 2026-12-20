#include "OpenGLRender.h"
#include <QDebug>
#include <QMovie>
#include <QShowEvent>
#include <QSurfaceFormat>
#include <utility>

// clang-format off
// 每个顶点依次存放位置 (x, y, z) 和纹理坐标 (u, v)。
static GLfloat vertices[] = {
    // x      y     z      u     v
     1.0f,  1.0f, 0.0f,  1.0f, 1.0f,  // 顶点 0
     1.0f, -1.0f, 0.0f,  1.0f, 0.0f,  // 顶点 1
    -1.0f, -1.0f, 0.0f,  0.0f, 0.0f,  // 顶点 2
    -1.0f,  1.0f, 0.0f,  0.0f, 1.0f,  // 顶点 3
};

// 每三个索引组成一个三角形。两个三角形共用顶点 1 和 3 之间的边。
static GLuint indices[] = {
    0, 1, 3,  // 第一个三角形
    1, 2, 3,  // 第二个三角形
};
// clang-format on

OpenGLRender::OpenGLRender(QWidget* parent, Qt::WindowFlags f) : QOpenGLWidget(parent, f)
{
    auto format{this->format()};
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    this->setFormat(format);

    this->setMouseTracking(true);
    label_ = new QLabel(this);
    label_->setAlignment(Qt::AlignCenter);
    label_->setTextFormat(Qt::PlainText);
    label_->setWordWrap(true);
    label_->setStyleSheet(QStringLiteral("color: #f2f2f2; background-color: #121212;"));
    label_->setMovie(
        new QMovie(QStringLiteral(":/UI/brown/center/loading.gif"), QByteArray(), label_));
    if (parent)
    {
        this->resize(parent->size());
    }
    this->label_->resize(this->size());
    this->setMinimumSize(400, 250);
}

OpenGLRender::~OpenGLRender()
{
    if (!this->isValid() || !this->program_)
    {
        return;
    }
    //获取上下文
    this->makeCurrent();
    //释放纹理
    freeTexYUV420P();
    delete program_;
    //释放VBO,EBO,VAO
    glDeleteBuffers(1, &VBO);
    glDeleteBuffers(1, &EBO);
    glDeleteVertexArrays(1, &VAO);
    this->doneCurrent();
}

void OpenGLRender::Repaint(AVFramePtr frame)
{
    //重绘视频数据
    if (!frame || frame->width <= 0 || frame->height <= 0)
    {
        return;
    }
    // 收到首帧后移除加载动画。
    if (label_)
    {
        delete label_;
        label_ = nullptr;
    }
    pendingFrame_ = std::move(frame);
    update();
}

bool OpenGLRender::GetPosRatio(MouseMove_Body& body)
{
    //需要获取当前鼠标位置
    auto const pos{this->mapFromGlobal(QCursor::pos())};
    if (this->m_rect.isEmpty() || !this->m_rect.contains(pos))
    {
        return false;
    }
    auto const localMousePos{pos - this->m_rect.topLeft()};
    //获取x,y相对于这个宽高的比值
    double x = (static_cast<double>(localMousePos.x()) / static_cast<double>(m_rect.width())) * 100;
    double y =
        (static_cast<double>(localMousePos.y()) / static_cast<double>(m_rect.height())) * 100;

    //设置这个结构体的x,y
    body.xl_ratio = static_cast<uint8_t>(x);
    body.xr_ratio = static_cast<uint8_t>((x - static_cast<double>(body.xl_ratio)) * 100);
    body.yl_ratio = static_cast<uint8_t>(y);
    body.yr_ratio = static_cast<uint8_t>((y - static_cast<double>(body.yl_ratio)) * 100);
    return true;
}

void OpenGLRender::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    if (label_ && label_->movie() && label_->movie()->state() == QMovie::NotRunning)
    {
        label_->movie()->start();
    }
}

void OpenGLRender::ShowStreamUnavailable(QString const& reason)
{
    if (label_)
    {
        if (auto* movie = label_->movie())
        {
            movie->stop();
            label_->setMovie(nullptr);
        }
        label_->setText(reason);
    }
}

void OpenGLRender::initializeGL()
{
    if (!this->initializeOpenGLFunctions())
    {
        qWarning() << "OpenGL 3.3 Core 初始化失败" << this->format();
        return;
    }

    this->program_ = new QOpenGLShaderProgram{};
    if (!this->program_->addShaderFromSourceFile(QOpenGLShader::Vertex, ":/UI/brown/vertex.vsh") ||
        !this->program_->addShaderFromSourceFile(QOpenGLShader::Fragment,
                                                 ":/UI/brown/fragment.fsh") ||
        !this->program_->link() || !this->program_->bind())
    {
        qWarning() << "着色器初始化失败" << this->program_->log();
        delete this->program_;
        this->program_ = nullptr;
        return;
    }

    // 每个采样值占一字节，按各平面的实际行跨度读取。
    this->options_.setAlignment(1);
    // 三个采样器分别使用纹理单元 0、1、2。
    program_->setUniformValue("tex_y", 0);
    program_->setUniformValue("tex_u", 1);
    program_->setUniformValue("tex_v", 2);

    //赋值这个坐标和纹理
    GLuint posAttr = GLuint(program_->attributeLocation("aPos"));
    GLuint texCoord = GLuint(program_->attributeLocation("aTexCoord"));

    //创建VAO
    glGenVertexArrays(1, &VAO);
    //绑定VAO
    glBindVertexArray(VAO);

    //创建VBO
    glGenBuffers(1, &VBO);
    glBindBuffer(GL_ARRAY_BUFFER, VBO);

    //创建EBO
    glGenBuffers(1, &EBO);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, EBO);

    //创建一个新的数据存储
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices,
                 GL_STATIC_DRAW);  //准备数组

    //将顶点索引传入EBO缓存
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
    //数值顶点坐标
    glVertexAttribPointer(posAttr, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(GLfloat), nullptr);
    //启用这个顶点数组
    glEnableVertexAttribArray(posAttr);

    //数组纹理坐标
    glVertexAttribPointer(texCoord,
                          2,
                          GL_FLOAT,
                          GL_FALSE,
                          5 * sizeof(GLfloat),
                          reinterpret_cast<GLvoid const*>(3 * sizeof(GLfloat)));

    //启用这个纹理
    glEnableVertexAttribArray(texCoord);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    //清空这个窗口颜色
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
}

void OpenGLRender::resizeGL(int w, int h)
{
    if (label_)
    {
        label_->resize(w, h);
    }
    UpdateVideoRect();
}

void OpenGLRender::UpdateVideoRect()
{
    if (m_size.isEmpty() || size().isEmpty())
    {
        m_rect = {};
        return;
    }

    QSize const scaled = m_size.scaled(size(), Qt::KeepAspectRatio);
    m_rect =
        QRect(QPoint((width() - scaled.width()) / 2, (height() - scaled.height()) / 2), scaled);
}

void OpenGLRender::paintGL()
{
    if (!this->program_)
    {
        return;
    }
    //重绘制之前清空上一次颜色
    glClear(GL_COLOR_BUFFER_BIT);

    if (pendingFrame_)
    {
        repaintTexYUV420P(std::move(pendingFrame_));
    }
    if (m_rect.isEmpty() || !texY_ || !texU_ || !texV_ || !program_->bind())
    {
        return;
    }

    // 鼠标使用 Qt 逻辑坐标，OpenGL 视口以帧缓冲像素计，并从左下角起算。
    qreal const scale = devicePixelRatioF();
    int const left = qRound(m_rect.x() * scale);
    int const top = qRound(m_rect.y() * scale);
    int const right = qRound((m_rect.x() + m_rect.width()) * scale);
    int const bottom = qRound((m_rect.y() + m_rect.height()) * scale);
    glViewport(left, qRound(height() * scale) - bottom, right - left, bottom - top);

    texY_->bind(0);
    texU_->bind(1);
    texV_->bind(2);

    //绑定VAO
    glBindVertexArray(VAO);

    //绘制
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);

    // 分别解绑三个纹理单元，保留纹理供下一帧复用。
    this->texV_->release(2);
    this->texU_->release(1);
    this->texY_->release(0);
    program_->release();
}

void OpenGLRender::repaintTexYUV420P(AVFramePtr frame)
{
    // 仅在首帧或分辨率变化时分配纹理。
    if (frame->width != m_size.width() || frame->height != m_size.height())
    {
        this->freeTexYUV420P();
        this->initTexYUV420P(frame);
    }

    options_.setRowLength(frame->linesize[0]);
    //设置图片数据
    texY_->setData(QOpenGLTexture::Red,
                   QOpenGLTexture::UInt8,
                   static_cast<void const*>(frame->data[0]),
                   &options_);
    options_.setRowLength(frame->linesize[1]);
    texU_->setData(QOpenGLTexture::Red,
                   QOpenGLTexture::UInt8,
                   static_cast<void const*>(frame->data[1]),
                   &options_);
    options_.setRowLength(frame->linesize[2]);
    texV_->setData(QOpenGLTexture::Red,
                   QOpenGLTexture::UInt8,
                   static_cast<void const*>(frame->data[2]),
                   &options_);
}

void OpenGLRender::initTexYUV420P(AVFramePtr frame)
{
    auto const createTexture = [](int _width, int _height) {
        auto* texture{new QOpenGLTexture{QOpenGLTexture::Target2D}};
        texture->setSize(_width, _height);
        texture->setMinMagFilters(QOpenGLTexture::Linear, QOpenGLTexture::Linear);
        texture->setWrapMode(QOpenGLTexture::ClampToEdge);
        texture->setFormat(QOpenGLTexture::R8_UNorm);
        texture->allocateStorage();
        return texture;
    };

    // YUV420P 的色度平面宽高减半，奇数向上取整。
    int const chromaWidth{(frame->width + 1) / 2};
    int const chromaHeight{(frame->height + 1) / 2};
    this->texY_ = createTexture(frame->width, frame->height);
    this->texU_ = createTexture(chromaWidth, chromaHeight);
    this->texV_ = createTexture(chromaWidth, chromaHeight);
    this->m_size = QSize{frame->width, frame->height};
    this->UpdateVideoRect();
}

void OpenGLRender::freeTexYUV420P()
{
    delete this->texY_;
    delete this->texU_;
    delete this->texV_;
    this->texY_ = this->texU_ = this->texV_ = nullptr;
}
