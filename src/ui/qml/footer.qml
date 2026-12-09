import QtQuick

Rectangle {
    id: footer

    // maps of key and label
    required property var hints

    color: Theme.bg_window

    Rectangle {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: Theme.border_width
        color: Theme.border
    }

    Row {
        anchors.left: parent.left
        anchors.leftMargin: Theme.footer_padding_h
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.footer_gap

        Repeater {
            model: footer.hints

            delegate: Row {
                id: entry

                required property var modelData

                spacing: Theme.key_label_gap

                KeyCap {
                    anchors.verticalCenter: parent.verticalCenter
                    text: entry.modelData.key
                }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    font: Theme.font_footer
                    color: Theme.fg_dim
                    text: entry.modelData.label
                }
            }
        }
    }
}
