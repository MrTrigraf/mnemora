import QtQuick
import QtQuick.Window

// A small line icon, drawn rather than loaded, in the color it's given.
// From Plain (MIT, David Heinemeier Hansson); home icon added for Mnemora.
Item {
    id: icon

    property string name
    property color color: "#666666"

    width: 16
    height: 16

    Canvas {
        id: canvas

        readonly property real dpr: Screen.devicePixelRatio
        width: icon.width * dpr
        height: icon.height * dpr
        transformOrigin: Item.TopLeft
        scale: 1 / dpr
        onDprChanged: requestPaint()

        onPaint: {
            var context = getContext("2d");
            context.setTransform(dpr * icon.width / 16, 0, 0, dpr * icon.height / 16, 0, 0);
            context.clearRect(0, 0, 16, 16);
            context.strokeStyle = icon.color;
            context.fillStyle = icon.color;
            context.lineWidth = 1.4;
            context.lineCap = "round";
            context.lineJoin = "round";
            context.beginPath();
            if (icon.name === "save") {
                context.moveTo(2.5, 2.5);
                context.lineTo(10.5, 2.5);
                context.lineTo(13.5, 5.5);
                context.lineTo(13.5, 13.5);
                context.lineTo(2.5, 13.5);
                context.closePath();
                context.moveTo(5.5, 2.5);
                context.lineTo(5.5, 6);
                context.lineTo(10, 6);
                context.lineTo(10, 2.5);
                context.moveTo(4.5, 13.5);
                context.lineTo(4.5, 9.5);
                context.lineTo(11.5, 9.5);
                context.lineTo(11.5, 13.5);
            } else if (icon.name === "lock") {
                context.moveTo(5.5, 7.5);
                context.lineTo(5.5, 5);
                context.arc(8, 5, 2.5, Math.PI, 0, false);
                context.lineTo(10.5, 7.5);
                context.moveTo(3.5, 7.5);
                context.lineTo(12.5, 7.5);
                context.lineTo(12.5, 13.5);
                context.lineTo(3.5, 13.5);
                context.closePath();
            } else if (icon.name === "help") {
                context.moveTo(13.5, 8);
                context.arc(8, 8, 5.5, 0, 2 * Math.PI, false);
                context.moveTo(6.3, 6.6);
                context.quadraticCurveTo(6.4, 4.9, 8, 4.9);
                context.quadraticCurveTo(9.7, 4.9, 9.7, 6.4);
                context.quadraticCurveTo(9.7, 7.4, 8.6, 7.9);
                context.quadraticCurveTo(8, 8.2, 8, 9.1);
                context.moveTo(8, 11.1);
                context.lineTo(8, 11.2);
            } else if (icon.name === "sidebar" || icon.name === "sidebarOpen") {
                context.rect(2.5, 3, 11, 10);
                context.moveTo(6.5, 3);
                context.lineTo(6.5, 13);
                context.stroke();
                if (icon.name === "sidebarOpen")
                    context.fillRect(2.5, 3, 4, 10);
                return;
            } else if (icon.name === "home") {
                context.moveTo(2.5, 7.5);
                context.lineTo(8, 2.5);
                context.lineTo(13.5, 7.5);
                context.moveTo(4, 6.5);
                context.lineTo(4, 13.5);
                context.lineTo(12, 13.5);
                context.lineTo(12, 6.5);
                context.moveTo(6.5, 13.5);
                context.lineTo(6.5, 9.5);
                context.lineTo(9.5, 9.5);
                context.lineTo(9.5, 13.5);
            } else if (icon.name === "file") {
                context.moveTo(4, 2.5);
                context.lineTo(9, 2.5);
                context.lineTo(12, 5.5);
                context.lineTo(12, 13.5);
                context.lineTo(4, 13.5);
                context.closePath();
                context.moveTo(9, 2.5);
                context.lineTo(9, 5.5);
                context.lineTo(12, 5.5);
            } else if (icon.name === "chevron") {
                context.moveTo(6.5, 5);
                context.lineTo(9.5, 8);
                context.lineTo(6.5, 11);
            } else if (icon.name === "chevron-left") {
                context.moveTo(9.5, 5);
                context.lineTo(6.5, 8);
                context.lineTo(9.5, 11);
            } else if (icon.name === "arrow-up") {
                context.moveTo(8, 13);
                context.lineTo(8, 3);
                context.moveTo(4.5, 6.5);
                context.lineTo(8, 3);
                context.lineTo(11.5, 6.5);
            } else if (icon.name === "close") {
                context.moveTo(4, 4);
                context.lineTo(12, 12);
                context.moveTo(12, 4);
                context.lineTo(4, 12);
            } else if (icon.name === "star") {
                context.moveTo(8, 2.2);
                context.lineTo(9.8, 6.0);
                context.lineTo(13.8, 6.5);
                context.lineTo(10.8, 9.4);
                context.lineTo(11.6, 13.5);
                context.lineTo(8, 11.5);
                context.lineTo(4.4, 13.5);
                context.lineTo(5.2, 9.4);
                context.lineTo(2.2, 6.5);
                context.lineTo(6.2, 6.0);
                context.closePath();
            } else if (icon.name === "book") {
                context.moveTo(3, 3);
                context.lineTo(3, 13);
                context.lineTo(8, 12);
                context.lineTo(13, 13);
                context.lineTo(13, 3);
                context.lineTo(8, 2);
                context.closePath();
                context.moveTo(8, 2);
                context.lineTo(8, 12);
            } else if (icon.name === "code") {
                context.moveTo(5.5, 5);
                context.lineTo(2.5, 8);
                context.lineTo(5.5, 11);
                context.moveTo(10.5, 5);
                context.lineTo(13.5, 8);
                context.lineTo(10.5, 11);
                context.moveTo(9, 3.5);
                context.lineTo(7, 12.5);
            } else if (icon.name === "tag") {
                context.moveTo(2.5, 2.5);
                context.lineTo(8, 2.5);
                context.lineTo(13.5, 8);
                context.lineTo(8, 13.5);
                context.lineTo(2.5, 8);
                context.closePath();
                context.moveTo(5.5, 5.5);
                context.lineTo(5.6, 5.5);
            } else if (icon.name === "check") {
                context.moveTo(3, 8.5);
                context.lineTo(6.5, 12);
                context.lineTo(13, 4.5);
            } else if (icon.name === "flag") {
                context.moveTo(4, 2.5);
                context.lineTo(4, 13.5);
                context.moveTo(4, 3.5);
                context.lineTo(12, 3.5);
                context.lineTo(10, 6.5);
                context.lineTo(12, 9.5);
                context.lineTo(4, 9.5);
            } else if (icon.name === "heart") {
                context.moveTo(8, 13);
                context.bezierCurveTo(2, 9, 2, 4.5, 5, 4.5);
                context.bezierCurveTo(6.5, 4.5, 7.5, 5.5, 8, 6.5);
                context.bezierCurveTo(8.5, 5.5, 9.5, 4.5, 11, 4.5);
                context.bezierCurveTo(14, 4.5, 14, 9, 8, 13);
            } else if (icon.name === "bookmark") {
                context.moveTo(4, 2.5);
                context.lineTo(12, 2.5);
                context.lineTo(12, 13.5);
                context.lineTo(8, 10.5);
                context.lineTo(4, 13.5);
                context.closePath();
            } else if (icon.name === "bulb") {
                context.moveTo(6, 10.5);
                context.bezierCurveTo(3, 8, 4, 3.5, 8, 3.5);
                context.bezierCurveTo(12, 3.5, 13, 8, 10, 10.5);
                context.lineTo(10, 12);
                context.lineTo(6, 12);
                context.closePath();
                context.moveTo(6.5, 13.5);
                context.lineTo(9.5, 13.5);
            } else if (icon.name === "rocket") {
                context.moveTo(8, 2.5);
                context.bezierCurveTo(11.5, 4.5, 12, 8, 10, 11);
                context.lineTo(6, 11);
                context.bezierCurveTo(4, 8, 4.5, 4.5, 8, 2.5);
                context.moveTo(6, 11);
                context.lineTo(5, 13.5);
                context.moveTo(10, 11);
                context.lineTo(11, 13.5);
                context.moveTo(8, 6.5);
                context.lineTo(8.1, 6.5);
            } else if (icon.name === "warning") {
                context.moveTo(8, 2.5);
                context.lineTo(14, 13);
                context.lineTo(2, 13);
                context.closePath();
                context.moveTo(8, 6);
                context.lineTo(8, 9.5);
                context.moveTo(8, 11.4);
                context.lineTo(8, 11.5);
            } else if (icon.name === "link") {
                context.moveTo(6.5, 9.5);
                context.lineTo(9.5, 6.5);
                context.moveTo(7, 4.5);
                context.lineTo(9.5, 2);
                context.bezierCurveTo(12, 2, 14, 4, 14, 6.5);
                context.lineTo(11.5, 9);
                context.moveTo(9, 11.5);
                context.lineTo(6.5, 14);
                context.bezierCurveTo(4, 14, 2, 12, 2, 9.5);
                context.lineTo(4.5, 7);
            } else if (icon.name === "list") {
                context.moveTo(5, 4);
                context.lineTo(13.5, 4);
                context.moveTo(5, 8);
                context.lineTo(13.5, 8);
                context.moveTo(5, 12);
                context.lineTo(13.5, 12);
                context.moveTo(2.5, 4);
                context.lineTo(2.6, 4);
                context.moveTo(2.5, 8);
                context.lineTo(2.6, 8);
                context.moveTo(2.5, 12);
                context.lineTo(2.6, 12);
            } else if (icon.name === "search") {
                context.moveTo(11, 11);
                context.lineTo(14, 14);
                context.moveTo(12.5, 7);
                context.arc(7, 7, 5.3, 0, 2 * Math.PI, false);
            } else if (icon.name === "settings") {
                context.moveTo(2.5, 4.5);
                context.lineTo(13.5, 4.5);
                context.moveTo(2.5, 8);
                context.lineTo(13.5, 8);
                context.moveTo(2.5, 11.5);
                context.lineTo(13.5, 11.5);
                context.moveTo(6.5, 2.8);
                context.arc(6, 4.5, 1.5, 0, 2 * Math.PI, false);
                context.moveTo(11, 6.3);
                context.arc(10.5, 8, 1.5, 0, 2 * Math.PI, false);
                context.moveTo(6, 9.8);
                context.arc(5.5, 11.5, 1.5, 0, 2 * Math.PI, false);
            } else if (icon.name === "plus") {
                context.moveTo(3, 8);
                context.lineTo(13, 8);
                context.moveTo(8, 3);
                context.lineTo(8, 13);
            } else if (icon.name === "minus") {
                context.moveTo(3, 8);
                context.lineTo(13, 8);
            } else if (icon.name === "git") {
                context.moveTo(4.5, 3.5);
                context.lineTo(4.5, 12.5);
                context.moveTo(4.5, 9.5);
                context.bezierCurveTo(4.5, 7.4, 6.4, 6.2, 8.4, 6.2);
                context.lineTo(9.9, 6.2);
                context.moveTo(6.1, 3.5);
                context.arc(4.5, 3.5, 1.6, 0, 2 * Math.PI, false);
                context.moveTo(13.1, 6.2);
                context.arc(11.5, 6.2, 1.6, 0, 2 * Math.PI, false);
                context.moveTo(6.1, 12.5);
                context.arc(4.5, 12.5, 1.6, 0, 2 * Math.PI, false);
            } else if (icon.name === "git-diff") {
                context.moveTo(2.5, 4.5);
                context.lineTo(8.5, 4.5);
                context.moveTo(5.5, 1.5);
                context.lineTo(5.5, 7.5);
                context.moveTo(8, 11.5);
                context.lineTo(14, 11.5);
            } else if (icon.name === "git-commit") {
                context.moveTo(1.5, 8);
                context.lineTo(5.6, 8);
                context.moveTo(10.4, 8);
                context.lineTo(14.5, 8);
                context.moveTo(8, 6.1);
                context.arc(8, 8, 1.9, 0, 2 * Math.PI, false);
            } else if (icon.name === "git-pull") {
                context.moveTo(8, 2.5);
                context.lineTo(8, 13);
                context.moveTo(4.8, 9.8);
                context.lineTo(8, 13);
                context.lineTo(11.2, 9.8);
            } else if (icon.name === "git-push") {
                context.moveTo(8, 13.5);
                context.lineTo(8, 3);
                context.moveTo(4.8, 6.2);
                context.lineTo(8, 3);
                context.lineTo(11.2, 6.2);
            } else if (icon.name === "git-refresh") {
                context.arc(8, 8, 5, 0.55, 5.35, false);
                context.moveTo(12.4, 3.3);
                context.lineTo(12.9, 5.9);
                context.lineTo(10.4, 5.4);
            } else {
                context.moveTo(2.5, 13);
                context.lineTo(2.5, 3.5);
                context.lineTo(6.5, 3.5);
                context.lineTo(8.5, 5.5);
                context.lineTo(13.5, 5.5);
                context.lineTo(13.5, 13);
                context.closePath();
            }
            context.stroke();
        }

        Connections {
            target: icon
            function onColorChanged() { canvas.requestPaint(); }
            function onNameChanged() { canvas.requestPaint(); }
        }
    }
}
