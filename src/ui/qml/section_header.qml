import QtQuick

Text {
    required text
    required property int row_height
    required property color text_color
    required property real row_opacity

    width: ListView.view.width
    height: row_height
    opacity: row_opacity
    leftPadding: Theme.header_padding_h
    rightPadding: Theme.header_padding_h
    topPadding: Theme.header_padding_top
    elide: Text.ElideRight
    font: Theme.font_header
    color: text_color
}
