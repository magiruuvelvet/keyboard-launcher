import QtQuick
import QtQuick.Layouts

// the full-text block above the key legend. C++ sets its texts, reads back what they measured and
// sets detail_height, 0 hides the block
Rectangle {
    id: footer

    required property list<footer_hint> hints
    required property int detail_height
    readonly property Item title_text: title
    readonly property Item subtitle_text: subtitle
    readonly property Item probe_text: probe

    // C++ measures footer font texts with it, which a Text's own layout matches whatever metrics and
    // device pixel ratio apply
    Text {
        id: probe
        visible: false
        textFormat: Text.PlainText
        font: Theme.font_footer
    }

    color: Theme.bg_window

    Rectangle {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: footer.detail_height
        clip: true
        color: Theme.bg_full_text

        Text {
            id: title
            anchors.top: parent.top
            anchors.topMargin: Theme.full_text_inset_v
            anchors.left: parent.left
            anchors.leftMargin: Theme.footer_padding_h
            anchors.right: parent.right
            anchors.rightMargin: Theme.footer_padding_h
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            maximumLineCount: Theme.full_text_max_lines
            elide: Text.ElideRight
            textFormat: Text.PlainText
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.line_height_title
            font: Theme.font_title
            color: Theme.fg_full_text
        }
        Text {
            id: subtitle
            anchors.top: title.bottom
            anchors.left: title.left
            anchors.right: title.right
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            maximumLineCount: Theme.full_text_max_lines
            elide: Text.ElideRight
            textFormat: Text.PlainText
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.line_height_subtitle
            font: Theme.font_subtitle
            color: Theme.fg_full_text_dim
        }
    }

    // after the block, which would cover it
    Rectangle {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: Theme.border_width
        color: Theme.border
    }

    Item {
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: Theme.footer_height

        // the same line as the footer's own top border while the full-text block is hidden
        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: Theme.border_width
            color: Theme.border
        }

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.footer_padding_h
            anchors.rightMargin: Theme.footer_padding_h
            spacing: Theme.footer_gap

            Repeater {
                model: footer.hints

                // its width range follows from its items, and only a detail fills
                delegate: RowLayout {
                    id: entry

                    required property footer_hint modelData

                    Layout.fillWidth: entry.modelData.has_detail
                    spacing: Theme.key_label_gap

                    Row {
                        spacing: Theme.key_separator_gap

                        Repeater {
                            model: entry.modelData.keys

                            // invisible children leave the row zero width
                            delegate: Row {
                                id: part

                                required property footer_part modelData

                                anchors.verticalCenter: parent.verticalCenter

                                KeyCap {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: part.modelData.is_key
                                    text: part.modelData.text
                                }
                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: !part.modelData.is_key
                                    font: Theme.font_footer
                                    color: Theme.fg_dim
                                    text: part.modelData.text
                                }
                            }
                        }
                    }
                    // measures the detail's minimum width while hidden
                    Text {
                        id: label
                        visible: !entry.modelData.has_detail
                        font: Theme.font_footer
                        color: Theme.fg_dim
                        text: entry.modelData.label
                    }
                    Text {
                        id: detail
                        visible: entry.modelData.has_detail
                        Layout.fillWidth: true
                        Layout.minimumWidth: label.implicitWidth
                        Layout.preferredWidth: entry.modelData.detail_width
                        Layout.maximumWidth: entry.modelData.detail_width
                        elide: Text.ElideMiddle
                        textFormat: Text.PlainText
                        font: Theme.font_footer
                        color: Theme.fg
                        text: entry.modelData.detail
                    }
                }
            }

            // takes the room no hint wants, which keeps the hints packed to the left
            Item {
                Layout.fillWidth: true
            }
        }
    }
}
