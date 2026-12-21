import bb.cascades 1.4

/*
 * Cascades chrome.
 *
 * Standard Cascades only:
 *   - TextInputActionItem carries the URL field (its grouped input has the
 *     submitKey and the submitted signal).
 *   - ActionItem entries: Tabs / Back on the bar, the rest in the built-in
 *     overflow menu.
 *   - WebView renders the page.
 *   - No custom bar, no custom menu, no PNG icons.
 */
Page {
    id: page

    property bool miniMode: false
    property bool syncingAddress: false
    property bool userTyping: false

    actionBarVisibility: miniMode ? ChromeVisibility.Hidden : ChromeVisibility.Visible

    function setAddress(value) {
        syncingAddress = true;
        urlInput.text = value;
        syncingAddress = false;
    }

    function navigate(value) {
        var url = String(value).replace(/^\s+|\s+$/g, "");
        if (!url)
            return;
        if (!/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(url))
            url = "http://" + url;
        userTyping = false;
        webView.url = url;
        setAddress(url);
    }

    actions: [
        TextInputActionItem {
            id: urlInput
            hintText: "Type search or address"
            maximumLength: 2048
            input {
                submitKey: SubmitKey.Go
                onSubmitted: page.navigate(urlInput.text)
            }
            onTextChanged: {
                if (! page.syncingAddress)
                    page.userTyping = true;
            }
        },
        ActionItem {
            title: "Tabs"
            onTriggered: tabsSheet.open()
        },
        ActionItem {
            title: "Back"
            enabled: webView.canGoBack
            onTriggered: webView.goBack()
        },
        ActionItem {
            title: "Forward"
            ActionBar.placement: ActionBarPlacement.InOverflow
            enabled: webView.canGoForward
            onTriggered: webView.goForward()
        },
        ActionItem {
            title: "Reload"
            ActionBar.placement: ActionBarPlacement.InOverflow
            onTriggered: webView.reload()
        },
        ActionItem {
            title: "Mini bar"
            ActionBar.placement: ActionBarPlacement.InOverflow
            onTriggered: page.miniMode = ! page.miniMode
        }
    ]

    content: Container {
        layout: DockLayout {}
        background: Color.Black

        WebView {
            id: webView
            horizontalAlignment: HorizontalAlignment.Fill
            verticalAlignment: VerticalAlignment.Fill
            url: "http://example.com"

            onUrlChanged: {
                if (! page.userTyping)
                    page.setAddress(url.toString());
            }
            onLoadProgressChanged: urlInput.status = loadProgress + "%";
            onLoadingChanged: {
                if (! webView.loading)
                    urlInput.status = "";
            }
            onTitleChanged: console.log("Brochure chrome: title " + title)
        }

        MiniActionBar {
            id: mini
            visible: page.miniMode
            urlText: urlInput.text.length ? urlInput.text : "example.com"
            secure: true
            onExpandRequested: page.miniMode = false
        }
    }

    attachedObjects: [
        Sheet {
            id: tabsSheet
            content: Page {
                titleBar: TitleBar {
                    title: "Tabs"
                    dismissAction: ActionItem {
                        title: "Close"
                        onTriggered: tabsSheet.close()
                    }
                }
                content: Container {
                    topPadding: ui.du(2)
                    leftPadding: ui.du(2)
                    rightPadding: ui.du(2)
                    layout: StackLayout {}

                    Label {
                        text: "1 tab open"
                        textStyle {
                            fontSize: FontSize.PointValue
                            fontSizeValue: 7
                        }
                    }

                    Button {
                        text: "New tab"
                        horizontalAlignment: HorizontalAlignment.Fill
                        onClicked: tabsSheet.close()
                    }
                }
            }
        }
    ]
}
