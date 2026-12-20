import QtQuick
import QtQuick.Shapes

// One of Bonito's own line icons, on a 24-unit grid. They are drawn rather
// than shipped as pictures so they take the theme's colors and stay crisp at
// any size.
Item {
    id: glyph

    property string name: "file"
    property color color: theme.foreground

    implicitWidth: 24
    implicitHeight: 24

    readonly property string path: {
        switch (name) {
        case "folder": return "M3 7h6l2 2h10v10H3z"
        case "text": return "M5 6h14M12 6v13M9 19h6"
        case "link": return "M10 14a4 4 0 0 1 0-6l3-3a4 4 0 0 1 6 6l-1.5 1.5M14 10a4 4 0 0 1 0 6l-3 3a4 4 0 0 1-6-6l1.5-1.5"
        case "command": return "M5 7l5 5l-5 5M12 17h7"
        case "script": return "M6 4h12v16H6zM9 9l2 2l-2 2M13 14h2"
        case "window": return "M3 5h18v14H3zM3 9h18"
        case "catalog": return "M8 6h12M8 12h12M8 18h12M4 6h.01M4 12h.01M4 18h.01"
        case "clipboard": return "M8 5H6v15h12V5h-2M9 3h6v4H9z"
        case "calc": return "M6 3h12v18H6zM9 7h6M9 12h.01M12 12h.01M15 12h.01M9 16h.01M12 16h.01M15 16h.01"
        case "action": return "M13 3l-8 11h6l-1 7l8-11h-6z"
        case "layout": return "M3 5h18v14H3zM12 5v14"
        case "keys": return "M3 7h18v10H3zM7 11h.01M11 11h.01M15 11h.01M8 14h8"
        case "theme": return "M12 3a9 9 0 1 0 0 18c1.1 0 1.5-.8 1.5-1.5c0-1-.8-1.2-.8-2.2c0-.9.7-1.6 1.6-1.6H17a4 4 0 0 0 4-4c0-4.7-4-8.7-9-8.7zM7.5 12h.01M10 7.5h.01M15 7.5h.01"
        case "app": return "M4 4h7v7H4zM13 4h7v7h-7zM4 13h7v7H4zM13 13h7v7h-7z"
        default: return "M6 3h8l4 4v14H6zM14 3v4h4"
        }
    }

    Shape {
        anchors.centerIn: parent
        width: 24
        height: 24
        scale: Math.min(glyph.width, glyph.height) / 24
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeColor: glyph.color
            strokeWidth: 1.6
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.path }
        }
    }
}
