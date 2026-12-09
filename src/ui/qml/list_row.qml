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
    required property real row_opacity

    width: ListView.view.width
    height: row_height
    opacity: row.row_opacity

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: Theme.row_margin
        anchors.rightMargin: Theme.row_margin
        color: row.background

        // reserved for the item image, empty without one
        Item {
            id: icon
            anchors.left: parent.left
            anchors.leftMargin: Theme.row_padding_h
            anchors.verticalCenter: parent.verticalCenter
            width: Theme.icon_size
            height: Theme.icon_size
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
                visible: row.has_hint
                font: Theme.font_footer
                color: Theme.fg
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
                width: parent.width
                elide: Text.ElideRight
                textFormat: Text.PlainText
                font: Theme.font_title
                color: Theme.fg
                text: row.title
            }
            Text {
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
