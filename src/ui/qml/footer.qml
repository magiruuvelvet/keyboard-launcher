import QtQuick

Rectangle {
    id: footer

    // maps with parts: key caps and label texts in order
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

                Repeater {
                    model: entry.modelData.parts

                    // invisible children leave the row zero width
                    delegate: Row {
                        id: part

                        required property var modelData

                        anchors.verticalCenter: parent.verticalCenter

                        KeyCap {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: part.modelData.is_key
                            text: part.modelData.text
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: part.modelData.is_label
                            font: Theme.font_footer
                            color: Theme.fg_dim
                            text: part.modelData.text
                        }
                    }
                }
            }
        }
    }
}
