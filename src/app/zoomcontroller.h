#pragma once

#include <QObject>
#include <QQmlEngine>

#include "core/motion.h"
#include "core/zoom.h"
#include "frameticker.h"

#include <QList>

/// Zoom and pan state of the viewer stage (port of `zoom.ts` plus the spec's gesture rules).
///
///   ZoomController {
///       id: zoom
///       imageWidth: post.width; imageHeight: post.height   // changing either resets zoom/pan
///       areaWidth: stage.width; areaHeight: stage.height   // viewing area (minus open panels)
///   }
///   Image { width: zoom.displayWidth; height: zoom.displayHeight
///           x: zoom.imageLeft; y: zoom.imageTop }
///   DragHandler { onActiveChanged: active ? zoom.dragBegin() : zoom.dragEnd(Date.now())
///                 onTranslationChanged: ... zoom.dragBy(dx, dy, Date.now()) }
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
///   moving           a thrown pan, an edge spring or a zoom spring is running
///   motionEnabled (RW) false when the system asks for reduced motion: everything is instant
/// Methods
///   reset()                    back to the baseline (keeps the image)
///   doubleClick(x, y), wheel(x, y, deltaY) (deltaY > 0 zooms out), pinchBy(x, y, factor),
///   zoomTo(scale, x, y), panBy(dx, dy)   pointer coordinates are in area pixels.
///   dragBegin(), dragBy(dx, dy, timeMs), dragEnd(timeMs)   a pointer drag of the image
///   advance(seconds)           one step of the running motion (the frame tick; tests)
///
/// Motion (docs/superpowers/specs/2026-12-14-gesture-physics-design.md):
///   * A drag follows the pointer. Past a pan limit the image gives way ever less (rubber band).
///     Released there, it springs back to the limit. Released while moving (>= 50 px/s over the
///     last 80 ms), it glides on with that velocity and slows by friction; a glide that reaches
///     a limit springs back from it. An axis that fits the area never moves.
///   * `doubleClick` and `wheel` set a goal scale (from the same rules as before) and a spring
///     takes the scale there. Every step shows what zooming straight to that scale around the
///     pointer would, so it ends exactly where the instant zoom did. Another `wheel` while it
///     runs moves the goal on and keeps the speed.
///   * A new drag stops any motion where it is. `pinchBy`, `zoomTo`, `panBy`, `reset` and every
///     change of the image or the area stop a glide or an edge spring and bring the pan back
///     inside its limits; they themselves are direct, as before (`panBy` is the trackpad's
///     two-finger pan, for which the system supplies the momentum).
///   * A zoom spring survives `panBy` and a change of the area: it goes on from the re-placed
///     image to the same goal scale. (The viewer widens the area and shifts the pan the moment
///     a zoom leaves the fit, which is during the spring's first step.)
///   * None of them ends a drag in progress: the image keeps following the pointer from where
///     they left it.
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
    Q_PROPERTY(bool moving READ moving NOTIFY movingChanged)
    Q_PROPERTY(bool motionEnabled READ motionEnabled WRITE setMotionEnabled NOTIFY motionEnabledChanged)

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
    bool moving() const { return m_moving; }
    bool motionEnabled() const { return m_motionEnabled; }
    void setMotionEnabled(bool enabled);

    static constexpr double velocityWindowMs = 80;
    static constexpr double glideMinSpeed = 50;   // px/s at release, below it nothing glides
    static constexpr double glideStopSpeed = 10;  // px/s, a glide ends below it
    static constexpr double edgeMaxSpeed = 3000;  // px/s carried into an edge spring

    Q_INVOKABLE void reset();
    Q_INVOKABLE void doubleClick(double x, double y);
    Q_INVOKABLE void wheel(double x, double y, double deltaY);
    Q_INVOKABLE void pinchBy(double x, double y, double factor);
    Q_INVOKABLE void zoomTo(double scale, double x, double y);
    Q_INVOKABLE void panBy(double dx, double dy);
    Q_INVOKABLE void dragBegin();
    Q_INVOKABLE void dragBy(double dx, double dy, double timeMs);
    Q_INVOKABLE void dragEnd(double timeMs);
    Q_INVOKABLE void advance(double seconds);

signals:
    void imageChanged();
    void areaChanged();
    void zoomChanged();
    void movingChanged();
    void motionEnabledChanged();

private:
    enum class Mode { Idle, Glide, Spring };
    struct Axis
    {
        Mode mode = Mode::Idle;
        panbooru::core::MotionState state;
        double raw = 0; // the pointer's pan during a drag, before the rubber band
        double edge = 0; // the limit an edge spring returns to
    };
    struct Sample
    {
        double time;
        double x;
        double y;
    };

    void apply(const panbooru::core::Zoom &zoom);
    void refit();
    double limitX() const;
    double limitY() const;
    void stopMotion(bool clampPan);
    void syncDrag();
    template <typename Act> void keepingZoom(Act act);
    void updateMoving();
    void startZoom(double goalScale, double x, double y);
    bool stepAxis(Axis &axis, double &pan, double limit, double seconds);
    void releaseAxis(Axis &axis, double pan, double limit, double velocity, bool thrown);

    panbooru::core::ZoomSize m_image{1, 1};
    panbooru::core::ZoomSize m_area{1, 1};
    panbooru::core::Zoom m_zoom;
    bool m_manual = false;

    bool m_motionEnabled = true;
    bool m_moving = false;
    bool m_dragging = false;
    Axis m_axisX;
    Axis m_axisY;
    QList<Sample> m_samples;
    bool m_zooming = false;
    panbooru::core::MotionState m_logScale; // ln(scale) while the zoom spring runs
    double m_goalScale = 1;
    panbooru::core::ZoomPoint m_zoomPointer;
    panbooru::core::Zoom m_zoomFrom; // where the zoom spring (or its last retarget) began
    FrameTicker m_ticker;
};
