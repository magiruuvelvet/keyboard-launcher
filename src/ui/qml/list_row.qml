import QtQuick

Item {
    id: row

    required property int row_height
    required property string title
    required property string subtitle
    required property bool has_subtitle
    required property color background
    required property string hint
    required property string hint_key
    required property bool has_hint
    required property int hint_width
    required property color hint_color
    required property real row_opacity
    required property string image
    required property int image_width
    required property int image_height
    required property bool highlighted

    // read by C++ for the full-text label
    readonly property alias title_truncated: title_text.truncated
    readonly property alias subtitle_truncated: subtitle_text.truncated

    width: ListView.view.width
    height: row_height
    opacity: row.row_opacity

    // fills the row margin at the window's left edge, up to the row background
    Rectangle {
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Theme.row_margin
        visible: row.highlighted
        color: Theme.accent
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: Theme.row_margin
        anchors.rightMargin: Theme.row_margin
        color: row.background

        // the item image or the fallback glyph at the size C++ fitted it to, centered in the slot
        Item {
            id: icon
            anchors.left: parent.left
            anchors.leftMargin: Theme.row_padding_h
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.icon_size
            height: Theme.icon_size

            Image {
                anchors.centerIn: parent
                width: row.image_width
                height: row.image_height
                cache: false
                source: row.image
            }
        }

        // invisible children leave the row zero width, which gives the text the room
        Row {
            id: hint_box
            anchors.right: parent.right
            anchors.rightMargin: Theme.row_padding_h
            anchors.verticalCenter: parent.verticalCenter
            spacing: Theme.key_label_gap

            KeyCap {
                anchors.verticalCenter: parent.verticalCenter
                visible: row.has_hint
                text: row.hint_key
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                width: row.hint_width
                visible: row.has_hint
                elide: Text.ElideMiddle
                textFormat: Text.PlainText
                font: Theme.font_footer
                color: row.hint_color
                text: row.hint
            }
        }

        Column {
            anchors.left: icon.right
            anchors.leftMargin: Theme.row_spacing
            anchors.right: hint_box.left
            anchors.rightMargin: Theme.row_spacing
            anchors.verticalCenter: parent.verticalCenter

            Text {
                id: title_text
                width: parent.width
                elide: Text.ElideRight
                textFormat: Text.PlainText
                font: Theme.font_title
                color: Theme.fg
                text: row.title
            }
            Text {
                id: subtitle_text
                width: parent.width
                visible: row.has_subtitle
                elide: Text.ElideRight
                textFormat: Text.PlainText
                font: Theme.font_subtitle
                color: Theme.fg_dim
                text: row.subtitle
            }
        }
    }
}
