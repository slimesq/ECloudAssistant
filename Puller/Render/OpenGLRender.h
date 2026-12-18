#ifndef OPENGLRENDER_H
#define OPENGLRENDER_H
#include <QLabel>
#include <QOpenGLWidget>
#include <QOpenGLFunctions_3_3_Core>
#include "AV_Common.h"
#include <QOpenGLTexture>
#include <QOpenGLShaderProgram>
#include <QOpenGLPixelTransferOptions>
#include "defin.h"

class OpenGLRender : public QOpenGLWidget, protected QOpenGLFunctions_3_3_Core
{
    Q_OBJECT
public:
    explicit OpenGLRender(QWidget* parent = nullptr, Qt::WindowFlags f = Qt::WindowFlags());
    OpenGLRender(OpenGLRender const&) = delete;
    OpenGLRender& operator=(OpenGLRender const&) = delete;
    virtual ~OpenGLRender();

public:
    virtual void Repaint(AVFramePtr frame);
    bool GetPosRatio(MouseMove_Body& body);

protected:
    void ShowStreamUnavailable(QString const& reason);
    virtual void showEvent(QShowEvent* event) override;
    virtual void initializeGL() override;
    virtual void resizeGL(int w, int h) override;
    virtual void paintGL() override;

private:
    void UpdateVideoRect();
    void repaintTexYUV420P(AVFramePtr frame);
    void initTexYUV420P(AVFramePtr frame);
    void freeTexYUV420P();

private:
    QLabel* label_ = nullptr;

    QOpenGLTexture* texY_ = nullptr;           // 存储亮度分量 Y
    QOpenGLTexture* texU_ = nullptr;           // 存储色度分量 U
    QOpenGLTexture* texV_ = nullptr;           // 存储色度分量 V
    QOpenGLShaderProgram* program_ = nullptr;  // 处理顶点坐标并将 YUV 转为 RGB
    QOpenGLPixelTransferOptions options_;      // 指定上传纹理时各平面的行跨度

    GLuint VBO = 0;  // 存储顶点位置和纹理坐标
    GLuint VAO = 0;  // 记录顶点属性的读取方式和 EBO 绑定
    GLuint EBO = 0;  // 存储组成两个三角形的顶点索引
    AVFramePtr pendingFrame_;
    QSize m_size;
    QRect m_rect;
};
#endif  // OPENGLRENDER_H
