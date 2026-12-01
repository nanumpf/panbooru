import QtQuick

// A plain arrow pointer (white with a dark edge). The tip is at (0, 0).
Canvas {
    width: 18; height: 26
    onPaint: {
        const c = getContext("2d");
        c.reset();
        c.beginPath();
        c.moveTo(1, 1); c.lineTo(1, 19); c.lineTo(5.5, 15); c.lineTo(8.5, 22); c.lineTo(11.5, 20.8);
        c.lineTo(8.6, 14); c.lineTo(14.5, 14); c.closePath();
        c.fillStyle = "white"; c.fill();
        c.lineWidth = 1.2; c.strokeStyle = "black"; c.stroke();
    }
}
