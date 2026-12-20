#pragma once

#include <QColor>
#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QString>

namespace ImageUtils {
class ImageCache;
}

class ImageViewerItem : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QObject *imageCacheObject READ imageCacheObject WRITE setImageCacheObject NOTIFY imageCacheObjectChanged)
    Q_PROPERTY(QString cacheKey READ cacheKey WRITE setCacheKey NOTIFY cacheKeyChanged)
    Q_PROPERTY(int cacheRevision READ cacheRevision WRITE setCacheRevision NOTIFY cacheRevisionChanged)

public:
    explicit ImageViewerItem(QQuickItem *parent = nullptr);

    QObject *imageCacheObject() const { return m_cacheObject; }
    void setImageCacheObject(QObject *cache);

    QString cacheKey() const { return m_key; }
    void setCacheKey(const QString &key);

    int cacheRevision() const { return m_revision; }
    void setCacheRevision(int revision);

    Q_INVOKABLE void zoomIn();
    Q_INVOKABLE void zoomOut();
    Q_INVOKABLE void resetView();

    void paint(QPainter *painter) override;

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

signals:
    void imageCacheObjectChanged();
    void cacheKeyChanged();
    void cacheRevisionChanged();

private:
    QImage currentImage() const;
    qreal fitScale(const QImage &image) const;
    void zoomBy(qreal factor);
    void clampPan();

    QObject *m_cacheObject = nullptr;
    QPointer<ImageUtils::ImageCache> m_cache;
    QString m_key;
    int m_revision = 0;
    qreal m_zoom = 0.0;
    QPointF m_pan;
    bool m_dragging = false;
    QPointF m_lastMouse;
};
