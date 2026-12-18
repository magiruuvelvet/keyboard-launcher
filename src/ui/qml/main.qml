import QtQuick
import QtQuick.Effects
import QtQml.Models

Window {
    id: root

    required property ResultModel results
    required property MenuModel menu
    readonly property QueryBinder query_binder: QueryBinder {
        target: input
    }
    readonly property ActionMenu action_menu: ActionMenu {
        menu: root.menu
    }
    // the full-text label is disabled in favor of the footer's block, kept for reconsideration
    // readonly property FullText full_text: FullText {}
    readonly property Item result_list: list
    readonly property Item footer_title: footer.title_text
    readonly property Item footer_subtitle: footer.subtitle_text
    readonly property Item footer_probe: footer_probe_text
    readonly property Item diagnostic_probe: diagnostic_probe_text

    visible: false
    color: "transparent"

    Binding {
        target: root.results
        property: "content_y"
        value: list.contentY
    }
    Binding {
        target: root.results
        property: "view_origin_y"
        value: list.originY
    }
    Binding {
        target: root.results
        property: "view_content_height"
        value: list.contentHeight
    }

    // C++ measures texts for delegates with these, set up like the delegates' own
    Text {
        id: footer_probe_text
        visible: false
        textFormat: Text.PlainText
        font: Theme.font_footer
    }
    Text {
        id: diagnostic_probe_text
        visible: false
        textFormat: Text.PlainText
        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        font: Theme.font_diagnostic
    }

    MultiEffect {
        source: frame_background
        anchors.fill: frame_background
        shadowEnabled: true
        shadowColor: Theme.shadow
        shadowBlur: Theme.shadow_blur
        blurMax: Theme.shadow_blur_max
        shadowVerticalOffset: Theme.shadow_offset
    }

    Rectangle {
        id: frame_background
        anchors.fill: parent
        anchors.margins: Theme.shadow_margin
        visible: false
        color: Theme.bg_window
        border.color: Theme.border
        border.width: Theme.border_width
    }

    Item {
        anchors.fill: frame_background
        anchors.margins: Theme.border_width

        Rectangle {
            id: input_row
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: Theme.input_height
            color: Theme.bg_input

            Item {
                anchors.fill: parent
                anchors.leftMargin: Theme.input_padding_h
                anchors.rightMargin: Theme.input_padding_h - Theme.cursor_width
                clip: true

                // the prompt text, while the masked input is empty
                Text {
                    anchors.fill: input
                    verticalAlignment: Text.AlignVCenter
                    visible: root.query_binder.prompting && input.length === 0
                    elide: Text.ElideRight
                    font: Theme.font_input
                    color: Theme.fg_dim
                    text: root.query_binder.placeholder
                }

                TextInput {
                    id: input
                    anchors.fill: parent
                    anchors.rightMargin: Theme.cursor_width
                    verticalAlignment: TextInput.AlignVCenter
                    focus: true
                    echoMode: root.query_binder.prompting ? TextInput.Password : TextInput.Normal
                    maximumLength: root.query_binder.max_length
                    font: Theme.font_input
                    color: Theme.fg
                    selectionColor: Theme.bg_selected
                    selectedTextColor: Theme.fg
                    cursorDelegate: Rectangle {
                        width: Theme.cursor_width
                        color: Theme.accent
                    }
                }
            }
        }

        Rectangle {
            id: separator
            anchors.top: input_row.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: root.results.separator_height
            color: Theme.border
        }

        ListView {
            id: list
            anchors.top: separator.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: root.results.viewport_height
            clip: true
            // C++ scrolls on navigation and wheel turns, without flick animations
            interactive: false
            boundsBehavior: Flickable.StopAtBounds
            pixelAligned: true
            topMargin: Theme.results_padding
            bottomMargin: Theme.results_padding
            model: root.results

            delegate: DelegateChooser {
                role: "kind"

                DelegateChoice {
                    roleValue: "header"
                    SectionHeader {}
                }
                DelegateChoice {
                    roleValue: "diagnostic"
                    DiagnosticRow {}
                }
                DelegateChoice {
                    roleValue: "list"
                    ListRow {}
                }
                DelegateChoice {
                    roleValue: "grid"
                    GridRow {}
                }
            }
        }

        // indicator only, pointer events go to the window's event filter
        Rectangle {
            anchors.top: list.top
            anchors.topMargin: root.results.scroll_thumb_y
            anchors.right: list.right
            anchors.rightMargin: Theme.scroll_thumb_inset
            width: Theme.scroll_thumb_width
            height: root.results.scroll_thumb_height
            visible: root.results.scroll_thumb_visible
            color: Theme.scroll_thumb
        }

        Footer {
            id: footer
            anchors.top: list.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: root.results.footer_height
            clip: true
            hints: root.results.footer
            detail_height: root.results.detail_height
        }
    }
}
