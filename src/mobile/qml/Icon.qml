// A line icon drawn from an SVG path on a 24x24 grid, in any color and size.
import QtQuick
import QtQuick.Shapes

Item {
    id: icon
    property string name
    property color color: Theme.text
    property bool filled: false
    implicitWidth: 24
    implicitHeight: 24

    readonly property var paths: ({
        "back": "M15 5l-7 7 7 7",
        "next": "M9 5l7 7-7 7",
        "close": "M6 6l12 12M18 6L6 18",
        "check": "M5 12.5l4.5 4.5L19 7.5",
        "plus": "M12 5v14M5 12h14",
        "minus": "M5 12h14",
        "search": "M17 11a6 6 0 1 1-12 0a6 6 0 1 1 12 0M20 20l-4.7-4.7",
        "home": "M4 11l8-7 8 7M6 9.5V20h12V9.5",
        "bookmark": "M7 3h10v18l-5-4-5 4z",
        "more": "M10.6 5a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0-2.8 0zM10.6 12a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0-2.8 0zM10.6 19a1.4 1.4 0 1 0 2.8 0a1.4 1.4 0 1 0-2.8 0z",
        "settings": "M4 7h10M18 7h2M4 17h2M10 17h10M18 7a2 2 0 1 1-4 0a2 2 0 1 1 4 0M10 17a2 2 0 1 1-4 0a2 2 0 1 1 4 0",
        "folder": "M3 6a1 1 0 0 1 1-1h5l2 3h9a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1z",
        "file": "M6 3h8l4 4v14H6z",
        "text": "M6 3h8l4 4v14H6zM9 12h6M9 16h6",
        "video": "M4 5h16v14H4zM10 9l5 3-5 3z",
        "audio": "M9 18V6l10-2v12M9 18a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M19 16a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0",
        "image": "M4 5h16v14H4zM4 16l5-5 4 4 3-3 4 4M16 9h.01",
        "archive": "M4 4h16v5H4zM5.5 9v11h13V9M10 13h4",
        "console": "M5 7l5 5-5 5M12 18h7",
        "network": "M14.5 5a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M7.5 18a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M21.5 18a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M10.9 7.3L6.2 15.8M13.1 7.3l4.7 8.5M7.5 18h9",
        "refresh": "M20 11a8 8 0 1 0-2.3 6.2M20 4v7h-7",
        "servers": "M5 4h14a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2zM5 13h14a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2zM7 7.5h.01M7 16.5h.01",
        "drive": "M5 13h14a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2zM5 13l2-8h10l2 8M7 16.5h.01",
        "undo": "M9 5L4 10l5 5M4 10h10a5 5 0 0 1 0 10h-3",
        "up": "M12 19V5M6 11l6-6 6 6",
        "down": "M12 5v14M6 13l6 6 6-6",
        "upload": "M12 15V4M7 9l5-5 5 5M5 15v5h14v-5",
        "phone": "M8 3h8a1.5 1.5 0 0 1 1.5 1.5v15A1.5 1.5 0 0 1 16 21H8a1.5 1.5 0 0 1-1.5-1.5v-15A1.5 1.5 0 0 1 8 3zM12 7v7M9 11.5l3 3 3-3",
        "copy": "M9 9h11v11H9zM5 15H4V4h11v1",
        "cut": "M9 7a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M9 17a2.5 2.5 0 1 1-5 0a2.5 2.5 0 1 1 5 0M8.4 8.6L20 18M8.4 15.4L20 6",
        "paste": "M8 5H5v16h14V5h-3M8 3h8v4H8z",
        "edit": "M5 19l1-4L16.5 4.5l3 3L9 18zM14.5 6.5l3 3",
        "trash": "M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13",
        "info": "M21 12a9 9 0 1 1-18 0a9 9 0 1 1 18 0M12 11v5M12 8h.01",
        "eye": "M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12zM15 12a3 3 0 1 1-6 0a3 3 0 1 1 6 0",
        "select": "M4 4h16v16H4zM8 12.5l3 3 5.5-6.5",
        "sort": "M7 5v14M3.5 15.5L7 19l3.5-3.5M14 6h7M14 12h5M14 18h3",
        "lock": "M7 11h10a2 2 0 0 1 2 2v5.5a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2V13a2 2 0 0 1 2-2zM8 11V8a4 4 0 0 1 8 0v3",
        "key": "M12 15a4 4 0 1 1-8 0a4 4 0 1 1 8 0M11 12l8.5-8.5M16 7l3 3",
        "scan": "M4 9V4h5M15 4h5v5M20 15v5h-5M9 20H4v-5M8 8h3v3H8zM13 13h3v3h-3zM13 8h3M8 13v3",
        "log": "M5 6h14M5 10h14M5 14h9M5 18h11",
        "stop": "M7 7h10v10H7z",
        "play": "M8 5l11 7-11 7z",
        "open": "M14 4h6v6M20 4l-9 9M18 14v6H4V6h6"
    })

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: Math.min(icon.width, icon.height) / 24
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: icon.color
            strokeWidth: 1.9
            fillColor: icon.filled ? icon.color : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: icon.paths[icon.name] || "" }
        }
    }
}
