#include "OpenGLRender.h"
//添加着色器
#include <QMovie>
#include <QShowEvent>
#include <QResizeEvent>
#include <utility>
#include "defin.h"

static GLfloat vertices[] = {1.0f,  1.0f,  0.0f, 1.0f, 1.0f, 1.0f,  -1.0f, 0.0f, 1.0f, 0.0f,
                             -1.0f, -1.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f,  0.0f, 0.0f, 1.0f};

//索引
static GLuint indices[] = {0, 1, 3, 1, 2, 3};

OpenGLRender::OpenGLRender(QWidget* parent, Qt::WindowFlags f) : QOpenGLWidget(parent, f)
{
    this->setMouseTracking(true);
    label_ = new QLabel(this);
    label_->setAlignment(Qt::AlignCenter);
    label_->setTextFormat(Qt::PlainText);
    label_->setWordWrap(true);
    label_->setStyleSheet(QStringLiteral("color: #f2f2f2; background-color: #121212;"));
    label_->setMovie(new QMovie(QStringLiteral(":/UI/brown/center/loading.gif"), QByteArray(), label_));
    label_->resize(parent->size());
    this->resize(parent->size());
    this->setMinimumSize(400, 250);
}

OpenGLRender::~OpenGLRender()
{
    //释放opengl上下文
    if (!isValid())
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
    //开始绘制的时候去结束
    if (label_)
    {
        label_->hide();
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

void OpenGLRender::ShowStreamUnavailable(const QString& reason)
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
    //初始化opengl
    initializeOpenGLFunctions();

    //加载脚本 顶点着色器，片段着色器
    program_ = new QOpenGLShaderProgram();
    program_->addShaderFromSourceFile(QOpenGLShader::Vertex, ":/UI/brown/vertex.vsh");
    program_->addShaderFromSourceFile(QOpenGLShader::Fragment, ":/UI/brown/fragment.fsh");
    //链接
    program_->link();

    //绑定YUV变量值
    program_->bind();
    program_->setUniformValue("tex_y", 0);
    program_->setUniformValue("tex_u", 1);
    program_->setUniformValue("tex_v", 2);  //后面数值就是索引，通过这个索引来去赋值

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

    const QSize scaled = m_size.scaled(size(), Qt::KeepAspectRatio);
    m_rect = QRect(QPoint((width() - scaled.width()) / 2, (height() - scaled.height()) / 2), scaled);
}

void OpenGLRender::paintGL()
{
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
    const qreal scale = devicePixelRatioF();
    const int left = qRound(m_rect.x() * scale);
    const int top = qRound(m_rect.y() * scale);
    const int right = qRound((m_rect.x() + m_rect.width()) * scale);
    const int bottom = qRound((m_rect.y() + m_rect.height()) * scale);
    glViewport(left, qRound(height() * scale) - bottom, right - left, bottom - top);

    texY_->bind(0);
    texU_->bind(1);
    texV_->bind(2);

    //绑定VAO
    glBindVertexArray(VAO);

    //绘制
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);

    //释放纹理
    texY_->release();
    texU_->release();
    texV_->release();
    //释放这个着色器程序
    program_->release();
}

void OpenGLRender::repaintTexYUV420P(AVFramePtr frame)
{
    //更新yuv420p纹理
    if (frame->width != m_size.width() || frame->height != m_size.height())
    {
        //释放yuv420p,重新初始化这个yuv
        freeTexYUV420P();
    }
    //重新初始化
    initTexYUV420P(frame);

    //传值
    options_.setImageHeight(frame->height);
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
    //初始化420p
    //初始化yuv纹理
    if (!texY_)
    {
        texY_ = new QOpenGLTexture(QOpenGLTexture::Target2D);
        //设置大小
        texY_->setSize(frame->width, frame->height);
        //纹理属性
        texY_->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
        texY_->setFormat(QOpenGLTexture::R8_UNorm);
        texY_->allocateStorage();
        //更新宽高
        m_size.setWidth(frame->width);
        m_size.setHeight(frame->height);
        //重置宽高
        UpdateVideoRect();
    }
    if (!texU_)
    {
        texU_ = new QOpenGLTexture(QOpenGLTexture::Target2D);
        //设置大小
        texU_->setSize(frame->width / 2, frame->height / 2);
        //纹理属性
        texU_->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
        texU_->setFormat(QOpenGLTexture::R8_UNorm);
        texU_->allocateStorage();
    }
    if (!texV_)
    {
        texV_ = new QOpenGLTexture(QOpenGLTexture::Target2D);
        //设置大小
        texV_->setSize(frame->width / 2, frame->height / 2);
        //纹理属性
        texV_->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
        texV_->setFormat(QOpenGLTexture::R8_UNorm);
        texV_->allocateStorage();
    }
}

void OpenGLRender::freeTexYUV420P()
{
    //释放资源
    if (texY_)
    {
        texY_->destroy();
        delete texY_;
        texY_ = nullptr;
    }
    if (texU_)
    {
        texU_->destroy();
        delete texU_;
        texU_ = nullptr;
    }
    if (texV_)
    {
        texV_->destroy();
        delete texV_;
        texV_ = nullptr;
    }
}
