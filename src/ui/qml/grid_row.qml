pragma ComponentBehavior: Bound

import QtQuick

Item {
    id: row

    required property int row_height
    required property list<grid_cell> cells
    required property int cell_width
    required property int cell_height
    required property int thumb_height

    // C++ reads the truncation of a cell's texts through the repeater's itemAt for the full-text label
    readonly property Item cell_items: cell_repeater

    width: ListView.view.width
    height: row_height

    Row {
        anchors.left: parent.left
        anchors.leftMargin: Theme.grid_margin
        spacing: Theme.grid_gap

        Repeater {
            id: cell_repeater
            model: row.cells

            delegate: Rectangle {
                id: cell

                required property grid_cell modelData
                readonly property alias title_truncated: title.truncated
                readonly property alias subtitle_truncated: subtitle.truncated

                width: row.cell_width
                height: row.cell_height
                color: cell.modelData.background
                opacity: cell.modelData.opacity
                border.width: cell.modelData.border_width
                border.color: Theme.accent

                // the image at the size C++ fitted it to, centered, the rest of the area stays blank
                Item {
                    id: thumb
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: Theme.cell_padding
                    height: row.thumb_height

                    Image {
                        anchors.centerIn: parent
                        width: cell.modelData.image_width
                        height: cell.modelData.image_height
                        cache: false
                        source: cell.modelData.image
                    }
                }

                Text {
                    id: title
                    anchors.top: thumb.bottom
                    anchors.topMargin: Theme.cell_title_gap
                    anchors.left: thumb.left
                    anchors.right: thumb.right
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    font: Theme.font_grid_title
                    color: Theme.fg
                    text: cell.modelData.title
                }

                Text {
                    id: subtitle
                    anchors.top: title.bottom
                    anchors.left: thumb.left
                    anchors.right: thumb.right
                    visible: cell.modelData.has_subtitle
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    font: Theme.font_grid_subtitle
                    color: Theme.fg_dim
                    text: cell.modelData.subtitle
                }
            }
        }
    }
}
