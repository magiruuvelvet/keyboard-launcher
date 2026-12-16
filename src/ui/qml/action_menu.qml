import QtQuick
import QtQuick.Effects

// C++ sets the flags, the transient parent and the geometry, which includes the shadow margin
// the width follows what the rows' texts measured: fallback fonts give advances that a prediction
// in C++ doesn't match
Window {
    id: menu_window

    required property MenuModel menu
    readonly property Item row_items: row_repeater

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

    Column {
        anchors.fill: frame
        anchors.margins: Theme.border_width
        topPadding: Theme.menu_padding_v

        Repeater {
            id: row_repeater
            model: menu_window.menu

            delegate: Item {
                id: entry

                required property string label
                required property string kind
                required property color background
                required property color kind_color
                // implicitWidth is the unelided width
                readonly property real texts_width: label_text.implicitWidth + kind_text.implicitWidth

                width: parent.width
                height: Theme.menu_row_height

                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.menu_row_margin
                    anchors.rightMargin: Theme.menu_row_margin
                    color: entry.background

                    Text {
                        id: kind_text
                        anchors.right: parent.right
                        anchors.rightMargin: Theme.menu_row_padding_h
                        anchors.verticalCenter: parent.verticalCenter
                        font: Theme.font_footer
                        color: entry.kind_color
                        text: entry.kind
                    }

                    Text {
                        id: label_text
                        anchors.left: parent.left
                        anchors.leftMargin: Theme.menu_row_padding_h
                        anchors.right: kind_text.left
                        anchors.rightMargin: Theme.row_spacing
                        anchors.verticalCenter: parent.verticalCenter
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        font: Theme.font_title
                        color: Theme.fg
                        text: entry.label
                    }
                }
            }
        }
    }
}
