#include "imagevieweritem.h"
#include "imagecache.h"

#include <QCursor>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>

ImageViewerItem::ImageViewerItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton);
    setOpaquePainting(false);
    setAntialiasing(true);
}

void ImageViewerItem::setImageCacheObject(QObject *cache)
{
    if (m_cacheObject == cache)
        return;
    m_cacheObject = cache;
    m_cache = qobject_cast<ImageUtils::ImageCache *>(cache);
    m_zoom = 0.0;
    m_pan = QPointF();
    emit imageCacheObjectChanged();
    update();
}

void ImageViewerItem::setCacheKey(const QString &key)
{
    if (m_key == key)
        return;
    m_key = key;
    m_zoom = 0.0;
    m_pan = QPointF();
    m_dragging = false;
    emit cacheKeyChanged();
    update();
}

void ImageViewerItem::setCacheRevision(int revision)
{
    if (m_revision == revision)
        return;
    m_revision = revision;
    emit cacheRevisionChanged();
    update();
}

QImage ImageViewerItem::currentImage() const
{
    if (!m_cache || m_key.isEmpty())
        return {};
    const ImageUtils::ImageResult result = m_cache->cachedResult(m_key);
    if (result.state != ImageUtils::ImageResult::State::Ready || result.image.isNull())
        return {};
    return result.image;
}

qreal ImageViewerItem::fitScale(const QImage &image) const
{
    if (image.isNull() || width() <= 0.0 || height() <= 0.0)
        return 0.0;
    return qMin(width() / static_cast<qreal>(image.width()),
                height() / static_cast<qreal>(image.height()));
}

void ImageViewerItem::zoomBy(qreal factor)
{
    if (m_zoom <= 0.0)
        m_zoom = 1.0;
    m_zoom = qBound<qreal>(0.25, m_zoom * factor, 12.0);
    if (std::abs(m_zoom - 1.0) < 0.001)
        m_zoom = 0.0;
    if (m_zoom <= 1.0)
        m_pan = QPointF();
    else
        clampPan();
    update();
}

void ImageViewerItem::zoomIn()
{
    zoomBy(1.25);
}

void ImageViewerItem::zoomOut()
{
    zoomBy(0.8);
}

void ImageViewerItem::resetView()
{
    m_zoom = 0.0;
    m_pan = QPointF();
    m_dragging = false;
    update();
}

void ImageViewerItem::clampPan()
{
    const QImage image = currentImage();
    if (image.isNull() || m_zoom <= 1.0) {
        m_pan = QPointF();
        return;
    }
    const qreal fit = fitScale(image);
    const qreal scale = fit * m_zoom;
    const qreal imageWidth = image.width() * scale;
    const qreal imageHeight = image.height() * scale;
    const qreal maxX = qMax<qreal>(0.0, (imageWidth - width()) / 2.0);
    const qreal maxY = qMax<qreal>(0.0, (imageHeight - height()) / 2.0);
    m_pan.setX(qBound(-maxX, m_pan.x(), maxX));
    m_pan.setY(qBound(-maxY, m_pan.y(), maxY));
}

void ImageViewerItem::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    clampPan();
    update();
}

void ImageViewerItem::paint(QPainter *painter)
{
    const QImage image = currentImage();
    if (image.isNull())
        return;
    const qreal fit = fitScale(image);
    if (fit <= 0.0)
        return;
    const qreal scale = m_zoom > 0.0 ? fit * m_zoom : fit;
    const qreal drawWidth = image.width() * scale;
    const qreal drawHeight = image.height() * scale;
    const QPointF center(width() / 2.0 + m_pan.x(), height() / 2.0 + m_pan.y());
    const QRectF target(center.x() - drawWidth / 2.0, center.y() - drawHeight / 2.0,
                        drawWidth, drawHeight);
    painter->save();
    painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter->drawImage(target, image);
    painter->restore();
}

void ImageViewerItem::wheelEvent(QWheelEvent *event)
{
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        event->ignore();
        return;
    }
    zoomBy(delta > 0 ? 1.25 : 0.8);
    event->accept();
}

void ImageViewerItem::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_zoom > 0.0) {
        m_dragging = true;
        m_lastMouse = event->position();
        setCursor(QCursor(Qt::ClosedHandCursor));
        event->accept();
        return;
    }
    event->ignore();
}

void ImageViewerItem::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragging || !(event->buttons() & Qt::LeftButton)) {
        event->ignore();
        return;
    }
    const QPointF delta = event->position() - m_lastMouse;
    m_lastMouse = event->position();
    m_pan += delta;
    clampPan();
    update();
    event->accept();
}

void ImageViewerItem::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        setCursor(QCursor(Qt::ArrowCursor));
        event->accept();
        return;
    }
    event->ignore();
}

void ImageViewerItem::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        resetView();
        event->accept();
        return;
    }
    event->ignore();
}
