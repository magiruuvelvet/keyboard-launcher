import QtQuick
import QtQuick.Effects

// C++ sets the flags, the transient parent, the texts and their width, reads back what the texts
// measured and sets the geometry, which includes the shadow margin. the texts measure themselves:
// fallback fonts give line heights and advances that a prediction in C++ doesn't match
Window {
    id: label_window

    // C++ sizes them and reads their sizes rather than the column's, which sizes itself on polish
    readonly property Item title_text: title
    readonly property Item subtitle_text: subtitle

    visible: false
    color: "transparent"

    MultiEffect {
        source: frame
        anchors.fill: frame
        shadowEnabled: true
        shadowColor: Theme.shadow
        shadowBlur: Theme.shadow_blur
        blurMax: Theme.shadow_blur_max
        shadowVerticalOffset: Theme.shadow_offset
    }

    Rectangle {
        id: frame
        anchors.fill: parent
        anchors.margins: Theme.shadow_margin
        visible: false
        color: Theme.bg_menu
        border.color: Theme.border
        border.width: Theme.border_width
    }

    // no right anchor: C++ sets the texts' width, which the window size follows
    Column {
        anchors.left: frame.left
        anchors.top: frame.top
        anchors.leftMargin: Theme.full_text_inset_h
        anchors.topMargin: Theme.full_text_inset_v

        Text {
            id: title
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            maximumLineCount: Theme.full_text_max_lines
            elide: Text.ElideRight
            textFormat: Text.PlainText
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.line_height_title
            font: Theme.font_title
            color: Theme.fg
        }
        Text {
            id: subtitle
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            maximumLineCount: Theme.full_text_max_lines
            elide: Text.ElideRight
            textFormat: Text.PlainText
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.line_height_subtitle
            font: Theme.font_subtitle
            color: Theme.fg_dim
        }
    }
}
