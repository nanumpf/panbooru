#pragma once

#include <QObject>
#include <QQmlEngine>

#include "core/zoom.h"

/// Zoom and pan state of the viewer stage (port of `zoom.ts` plus the spec's gesture rules).
///
///   ZoomController {
///       id: zoom
///       imageWidth: post.width; imageHeight: post.height   // changing either resets zoom/pan
///       areaWidth: stage.width; areaHeight: stage.height   // viewing area (minus open panels)
///   }
///   Image { width: zoom.displayWidth; height: zoom.displayHeight
///           x: zoom.imageLeft; y: zoom.imageTop }
///   DragHandler { onTranslationChanged: ... zoom.panBy(dx, dy) }
///   TapHandler  { onDoubleTapped: zoom.doubleClick(point.position.x, point.position.y) }
///   WheelHandler { acceptedModifiers: Qt.ControlModifier  // Cmd on macOS
///                  onWheel: zoom.wheel(point.position.x, point.position.y, event.angleDelta.y *
///                  -1) }
///   PinchHandler { onScaleChanged: zoom.pinchBy(centroid.x, centroid.y, delta) }
///
/// Rules (docs/spec/Panbooru-UI-Decisions.md, "Viewer gestures and zoom"):
///   * Fit baseline: images of 1920x1080 or larger (either axis) fit the area; smaller ones show
///     at native size, shrunk only to fit. The baseline is also the minimum zoom.
///   * `doubleClick` at the baseline zooms to 100% around the pointer, or to 2x the baseline
///     when the baseline is already >= 100%; above the baseline it resets to the baseline.
///   * Panning is clamped per axis; an axis that fits stays centered. Max zoom is 8x.
///   * Changing the image resets zoom and pan. Changing the area re-fits while at the baseline
///     and keeps the manual scale (re-clamped) once the user has zoomed.
///
/// Properties (read-only unless noted)
///   imageWidth, imageHeight (RW) source pixels;  areaWidth, areaHeight (RW) viewing area px
///   scale            current scale (1 = 100%);  percent: rounded scale * 100
///   panX, panY       offset of the image center from the area center (px)
///   baseline         fit/native scale used as minimum zoom;  atBaseline: not zoomed in
///   manual           true once the user zoomed in (area changes then keep the scale)
///   canPan           image overflows the area on some axis (show grab cursor)
///   displayWidth/Height, imageLeft/imageTop   the image box inside the area
///   needsOriginal    the 1920x1080 display derivative would be upscaled; load the original
///   maxScale         8
/// Methods
///   reset()                    back to the baseline (keeps the image)
///   doubleClick(x, y), wheel(x, y, deltaY) (deltaY > 0 zooms out), pinchBy(x, y, factor),
///   zoomTo(scale, x, y), panBy(dx, dy)   pointer coordinates are in area pixels.
class ZoomController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(double imageWidth READ imageWidth WRITE setImageWidth NOTIFY imageChanged)
    Q_PROPERTY(double imageHeight READ imageHeight WRITE setImageHeight NOTIFY imageChanged)
    Q_PROPERTY(double areaWidth READ areaWidth WRITE setAreaWidth NOTIFY areaChanged)
    Q_PROPERTY(double areaHeight READ areaHeight WRITE setAreaHeight NOTIFY areaChanged)
    Q_PROPERTY(double scale READ scale NOTIFY zoomChanged)
    Q_PROPERTY(int percent READ percent NOTIFY zoomChanged)
    Q_PROPERTY(double panX READ panX NOTIFY zoomChanged)
    Q_PROPERTY(double panY READ panY NOTIFY zoomChanged)
    Q_PROPERTY(double baseline READ baseline NOTIFY zoomChanged)
    Q_PROPERTY(bool atBaseline READ atBaseline NOTIFY zoomChanged)
    Q_PROPERTY(bool manual READ manual NOTIFY zoomChanged)
    Q_PROPERTY(bool canPan READ canPan NOTIFY zoomChanged)
    Q_PROPERTY(double displayWidth READ displayWidth NOTIFY zoomChanged)
    Q_PROPERTY(double displayHeight READ displayHeight NOTIFY zoomChanged)
    Q_PROPERTY(double imageLeft READ imageLeft NOTIFY zoomChanged)
    Q_PROPERTY(double imageTop READ imageTop NOTIFY zoomChanged)
    Q_PROPERTY(bool needsOriginal READ needsOriginal NOTIFY zoomChanged)
    Q_PROPERTY(double maxScale READ maxScale CONSTANT)

public:
    explicit ZoomController(QObject *parent = nullptr);

    double imageWidth() const { return m_image.width; }
    void setImageWidth(double width);
    double imageHeight() const { return m_image.height; }
    void setImageHeight(double height);
    double areaWidth() const { return m_area.width; }
    void setAreaWidth(double width);
    double areaHeight() const { return m_area.height; }
    void setAreaHeight(double height);

    double scale() const { return m_zoom.scale; }
    int percent() const;
    double panX() const { return m_zoom.x; }
    double panY() const { return m_zoom.y; }
    double baseline() const;
    bool atBaseline() const { return !m_manual; }
    bool manual() const { return m_manual; }
    bool canPan() const;
    double displayWidth() const { return m_image.width * m_zoom.scale; }
    double displayHeight() const { return m_image.height * m_zoom.scale; }
    double imageLeft() const;
    double imageTop() const;
    bool needsOriginal() const;
    double maxScale() const { return panbooru::core::maxScale; }

    Q_INVOKABLE void reset();
    Q_INVOKABLE void doubleClick(double x, double y);
    Q_INVOKABLE void wheel(double x, double y, double deltaY);
    Q_INVOKABLE void pinchBy(double x, double y, double factor);
    Q_INVOKABLE void zoomTo(double scale, double x, double y);
    Q_INVOKABLE void panBy(double dx, double dy);

signals:
    void imageChanged();
    void areaChanged();
    void zoomChanged();

private:
    void apply(const panbooru::core::Zoom &zoom);
    void refit();

    panbooru::core::ZoomSize m_image{1, 1};
    panbooru::core::ZoomSize m_area{1, 1};
    panbooru::core::Zoom m_zoom;
    bool m_manual = false;
};
