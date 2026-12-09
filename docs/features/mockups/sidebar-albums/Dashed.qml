import QtQuick

// Dashed rounded outline, as NavRow draws it for temporary (open but unpinned) albums.
Canvas {
    property color stroke: "#424957"
    property real r: 8
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d");
        ctx.reset();
        ctx.strokeStyle = stroke;
        ctx.lineWidth = 1;
        ctx.setLineDash([3, 3]);
        const w = width - 1, h = height - 1;
        ctx.beginPath();
        ctx.moveTo(r + 0.5, 0.5);
        ctx.arcTo(w, 0.5, w, h, r);
        ctx.arcTo(w, h, 0.5, h, r);
        ctx.arcTo(0.5, h, 0.5, 0.5, r);
        ctx.arcTo(0.5, 0.5, w, 0.5, r);
        ctx.stroke();
    }
}
