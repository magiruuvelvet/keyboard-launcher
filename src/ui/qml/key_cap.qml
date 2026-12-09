import QtQuick

Item {
    id: cap

    property string text

    implicitWidth: label.implicitWidth
    implicitHeight: label.implicitHeight

    Rectangle {
        anchors.fill: parent
        color: Theme.bg_key
        border.color: Theme.border
        border.width: Theme.border_width
    }

    Text {
        id: label
        leftPadding: Theme.key_padding_h
        rightPadding: Theme.key_padding_h
        topPadding: Theme.key_padding_v
        bottomPadding: Theme.key_padding_v
        font: Theme.font_key
        color: Theme.fg
        text: cap.text
    }
}
