/*
 * Brochure chrome script.
 *
 * Runs inside the chrome WebView.  The markup and CSS are the stock BB10
 * browser chrome; this file replaces BlackBerry's browser.js with a small,
 * readable controller that talks to Android through window.Brochure (see
 * BrochureBridge.java).  There is no BB10 API contract here.
 */
(() => {
    'use strict';

    const Brochure = window.Brochure;
    const tabs = [];
    let activeId = null;
    let urlEditing = false;
    let startMode = false;
    // The action bar has two states, as on BB10: expanded (the 80px bar) or
    // contracted to the 30px mini bar at the very bottom.
    let barContracted = false;
    // Bumped on every editing transition so stale blur timeouts are ignored.
    let editGeneration = 0;
    // Set while the clear button acts, so re-entering editing cannot restore
    // the address that was just cleared.
    let suppressAddressRefill = false;
    let overlayDepth = 0;
    let contentOffset = 0;
    let loading = false;
    const startPage = 'about:blank';

    const el = {};

    function $(id) {
        return document.getElementById(id);
    }

    function displayUrl(url) {
        if (!url || url === 'about:blank')
            return '';
        return url.replace(/^[a-z]+:\/\//i, '').replace(/\/.*$/, '');
    }

    function create(tag, className, text) {
        const node = document.createElement(tag);
        if (className)
            node.className = className;
        if (text !== undefined)
            node.textContent = text;
        return node;
    }

    // ------------------------------------------------------------ events in

    window.BrochureEvents = {
        dispatch: function (name, json) {
            let data = {};
            try {
                data = JSON.parse(json);
            } catch (e) {
            }
            switch (name) {
                case 'pageStarted': onPageStarted(data); break;
                case 'pageCommitted': onPageCommitted(data); break;
                case 'pageFinished': onPageFinished(data); break;
                case 'pageFailed': onPageFinished(data); break;
                case 'urlChanged': onUrlChanged(data); break;
                case 'securityChanged': syncTab(data); updateMiniBar(); break;
                case 'suggestions': if (suggestionsHandler) suggestionsHandler(data); break;
                case 'findResult': onFindResult(data); break;
                case 'downloadRequest': onDownloadRequest(data); break;
                case 'sslError': onSslError(data); break;
                case 'httpAuth': onHttpAuth(data); break;
                case 'titleChanged': onTitleChanged(data); break;
                case 'progress': onProgress(data); break;
                case 'tabClosed': removeTabRow(data.id); break;
                case 'contextMenu': showContextMenu(data); break;
                case 'dialog': showScriptDialog(data); break;
                case 'download': showMessage(`Download started: ${data.filename}`); break;
                case 'openWindow': openPopupTab(); break;
                case 'scrollUp': onScrollUp(); break;
                case 'scrollDown': onScrollDown(); break;
                default: break;
            }
        }
    };

    // --------------------------------------------------------------- tabs

    function tabById(id) {
        for (let i = 0; i < tabs.length; i++)
            if (tabs[i].id === id)
                return tabs[i];
        return null;
    }

    function activeTab() {
        return tabById(activeId);
    }

    function newTab(url, isPrivate) {
        const id = isPrivate ? Brochure.createPrivateTab() : Brochure.createTab();
        const tab = { id: id, url: '', title: '', canGoBack: false, canGoForward: false,
            security: 'none', isPrivate: !!isPrivate };
        tabs.push(tab);
        selectTab(id);
        if (!url) {
            const homepage = readSettings().homepage;
            if (homepage)
                url = homepage;
        }
        if (url)
            Brochure.loadUrl(id, url);
        renderTabs();
        return tab;
    }

    function selectTab(id) {
        activeId = id;
        Brochure.selectTab(id);
        const tab = tabById(id);
        if (tab) {
            el.urlfield.value = displayUrl(tab.url);
            el.title.textContent = tab.title || '';
        }
        setNavigationState(tab);
        setStartMode(!tab || !tab.url || tab.url === 'about:blank');
        layout();
        renderTabs();
    }

    function closeTab(id) {
        let index = -1;
        for (let i = 0; i < tabs.length; i++)
            if (tabs[i].id === id)
                index = i;
        if (index < 0)
            return;
        tabs.splice(index, 1);
        Brochure.closeTab(id);
        if (id === activeId) {
            if (tabs.length)
                selectTab(tabs[Math.min(index, tabs.length - 1)].id);
            else
                newTab(null);
        }
        renderTabs();
    }

    // ---------------------------------------------------------- page events

    function syncTab(data) {
        const tab = tabById(data.id);
        if (!tab)
            return null;
        if (data.url !== undefined)
            tab.url = data.url;
        if (data.title !== undefined)
            tab.title = data.title;
        if (data.canGoBack !== undefined)
            tab.canGoBack = data.canGoBack;
        if (data.canGoForward !== undefined)
            tab.canGoForward = data.canGoForward;
        if (data.security !== undefined)
            tab.security = data.security;
        if (data.id === activeId) {
            if (!urlEditing)
                el.urlfield.value = displayUrl(tab.url);
            el.title.textContent = tab.title || '';
            setNavigationState(tab);
        }
        renderTabs();
        return tab;
    }

    function onPageStarted(data) {
        const tab = syncTab(data);
        if (!tab || data.id !== activeId)
            return;
        // A navigation wins over address editing: leaving the bar in its
        // editing layout here used to freeze it with the previous URL while
        // the new page loaded (syncTab and contractBar both skip while
        // urlEditing).
        if (urlEditing)
            exitEditing();
        loading = true;
        el.stop.classList.remove('hidden');
        document.body.classList.add('brochure-page-active');
        /* about:blank is the empty tab's placeholder, not content: keep the
         * start page visible over it. */
        setStartMode(!tab.url || tab.url === 'about:blank');
        setProgress(10);
        showPage();
    }

    function onPageCommitted(data) {
        syncTab(data);
    }

    function onPageFinished(data) {
        const tab = syncTab(data);
        if (!tab || data.id !== activeId)
            return;
        loading = false;
        el.stop.classList.add('hidden');
        setProgress(100);
        if (tab.title)
            document.title = tab.title;
        if (document.activeElement?.blur)
            document.activeElement.blur();
        // BB10 minimizes the address bar once the page is loaded; only the
        // 30px mini bar stays.  Tapping it brings the full bar back.
        if (!urlEditing && overlayDepth === 0 && !startMode) {
            contractBar();
            scrollGuardUntil = Date.now() + 600;
        }
    }

    // The action bar follows the scroll direction: scrolling up (swipe
    // down) slides it in, scrolling down (swipe up) slides it out.
    // Right after a page becomes visible the WebView resets its scroll to the
    // top - a huge upward jump that is not the user scrolling - so reveals
    // are ignored briefly after a load.
    let scrollGuardUntil = 0;

    function onScrollUp() {
        if (Date.now() < scrollGuardUntil)
            return;
        if (overlayDepth === 0 && !startMode && !urlEditing)
            expandBar();
    }

    function onScrollDown() {
        if (overlayDepth === 0 && !startMode && !urlEditing && !barContracted)
            contractBar();
    }

    function onUrlChanged(data) {
        syncTab(data);
        updateMiniBar();
    }

    function onTitleChanged(data) {
        syncTab(data);
    }

    function onProgress(data) {
        if (data.id !== activeId)
            return;
        setProgress(data.progress);
        if (data.progress >= 100) {
            loading = false;
            el.stop.classList.add('hidden');
        }
    }

    function positionProgress() {
        if (!el.progress)
            return;
        const bar = barContracted ? el.miniBar : el.actionBar;
        const height = bar ? Math.round(bar.getBoundingClientRect().height) : 0;
        el.progress.style.bottom = `${height}px`;
    }

    function setProgress(percent) {
        if (!el.progress)
            return;
        positionProgress();
        if (percent >= 100) {
            el.progress.style.width = '100%';
            el.progress.classList.remove('active');
            setTimeout(() => {
                if (!el.progress.classList.contains('active'))
                    el.progress.style.width = '0';
            }, 300);
            return;
        }
        el.progress.classList.add('active');
        el.progress.style.width = `${Math.max(2, percent)}%`;
    }

    function setNavigationState(tab) {
        if (!tab)
            return;
        if (tab.canGoBack)
            el.back.classList.remove('cant-go-back');
        else
            el.back.classList.add('cant-go-back');
    }

    // ------------------------------------------------------------- layout

    function layout() {
        if (activeId === null)
            return;
        // The content ends at the minimized address bar (#mini-bar), the way
        // BB10 lays it out; the expanded action bar overlays the page bottom.
        const mini = el.miniBar ? el.miniBar.getBoundingClientRect().height : 30;
        const width = Math.round(window.innerWidth);
        const height = Math.round(window.innerHeight - mini);
        Brochure.log(`layout ${width}x${height}`);
        Brochure.setGeometry(activeId, 0, 0, width, Math.max(0, height));
    }

    function setStartMode(on) {
        Brochure.log(`start mode ${on} active=${activeId}`);
        if (!el.start)
            return;
        startMode = on;
        if (!on && selecting) {
            selecting = false;
            selectedUrls = {};
        }
        if (on) {
            expandBar();
            refreshStartPage();
        }
        el.start.classList.toggle('hidden', !on);
        if (activeId !== null)
            Brochure.setPageVisible(activeId, !on);
    }

    function showPage() {
        updateStacking();
    }

    /**
     * Decides which WebView is in front.  The chrome must be on top while an
     * overlay (menu, dialog, screen) is open or the action bar is expanded;
     * otherwise the page is in front so it can take touches and scroll.
     * The page WebView stops 30px above the bottom, so the mini bar stays
     * tappable even when the page is in front.
     */
    function updateStacking() {
        const chromeOnTop = overlayDepth > 0 || !barContracted;
        Brochure.log(`stacking chromeOnTop=${chromeOnTop} contracted=${barContracted} overlays=${overlayDepth}`);
        Brochure.setOverlayVisible(chromeOnTop);
        if (Brochure.setPointerState && el.actionBar)
            Brochure.setPointerState(overlayDepth > 0,
                Math.round(el.actionBar.getBoundingClientRect().top));
    }

    function updateMiniBar() {
        if (!barContracted)
            return;
        const tab = activeTab();
        const url = tab?.url && tab.url !== 'about:blank' ? tab.url : '';
        el.miniBarUrl.textContent = url ? displayUrl(url) : '';
        // Stock browser.js setCertIcon: the lock reflects the connection.
        // WebView exposes no certificate details, but it does report SSL
        // failures and mixed content, so use those states when known.
        let icon = '';
        if (url) {
            if (tab.security === 'failed')
                icon = "url('assets/cs_unknown_certificate1.png')";
            else if (tab.security === 'mixed')
                icon = "url('assets/cs_mixed_content2.png')";
            else if (/^https:/i.test(url))
                icon = "url('assets/cs_dv_pad_lock1.png')";
        }
        el.miniBarCert.style.backgroundImage = icon;
        el.miniBarCert.classList.toggle('hidden', !icon);
    }

    /** Contracts the action bar to the 30px mini bar and hands the page its touches. */
    function contractBar() {
        if (barContracted)
            return;
        barContracted = true;
        document.body.classList.add('brochure-bar-contracted');
        positionProgress();
        updateMiniBar();
        Brochure.log('bar contracted');
        updateStacking();
    }

    /** Brings the full 80px action bar back. */
    function expandBar() {
        if (!barContracted)
            return;
        barContracted = false;
        document.body.classList.remove('brochure-bar-contracted');
        positionProgress();
        Brochure.log('bar expanded');
        updateStacking();
    }

    /**
     * Slides the browsing content sideways while a menu is revealed, the way
     * the BB10 Browser does: the tab menu pushes it right, the overflow menu
     * pushes it left.  The start page is chrome content, so it is transformed
     * too; the action bar stays put.
     */
    function setContentOffset(offset) {
        contentOffset = offset;
        Brochure.log(`content offset ${offset}`);
        if (Brochure.setPageOffset)
            Brochure.setPageOffset(offset);
        if (el.start)
            el.start.style.transform = offset ? `translateX(${offset}px)` : '';
    }

    function showOverlay() {
        expandBar();
        overlayDepth++;
        updateStacking();
    }

    function hideOverlay() {
        overlayDepth = Math.max(0, overlayDepth - 1);
        updateStacking();
    }

    // -------------------------------------------------------- overflow menu

    // The stock overflow menu is state dependent.  With no page loaded (the
    // new tab page) BB10 uses q = [Settings, Downloads, Select Items,
    // Forward, More]: More is dropped when there is nothing extra, Select
    // Items only in private browsing, and Forward is disabled unless the
    // history can go forward (browser.js enableItem/disableItem).
    function overflowItems() {
        const tab = activeTab();
        const hasPage = tab?.url && tab.url !== 'about:blank';
        if (!hasPage) {
            return [
                { name: 'Settings', icon: 'ic_settings.png', run: showSettings },
                { name: 'Downloads', icon: 'ic_downloads.png', run: showDownloads },
                { name: 'Select Items', icon: 'ic_select_more.png', run: startSelection },
                { name: 'Forward', icon: 'ic_next.png', disabled: !tab?.canGoForward, run: function () {
                    if (activeId !== null)
                        Brochure.goForward(activeId);
                } }
            ];
        }
        return pageOverflowItems();
    }

    // With a page open BB10 uses V = [Settings, Downloads, Select Items,
    // Save Page, Site Info, Add to Home Screen, Add Bookmark, Reader,
    // Find on Page, Forward, Reload, More] and then applies the rules from
    // browser.js showOverflowMenu: Select Items is removed, Forward and
    // Save Page are enabled by state, Add to Home Screen by URL scheme,
    // Add/Edit Bookmark swap, More only exists when a context menu callback
    // is passed (there is none here, so it is removed).
    function pageOverflowItems() {
        const tab = activeTab();
        const url = tab?.url || '';
        const isPrivate = !!tab?.isPrivate;
        const items = [];
        function add(name, icon, run, disabled) {
            items.push({ name: name, icon: icon, run: run, disabled: !!disabled });
        }
        add('Settings', 'ic_settings.png', showSettings);
        add('Downloads', 'ic_downloads.png', showDownloads);
        add('Save Page', 'ic_save_webpage.png', () => {
            if (activeId !== null)
                Brochure.printPage(activeId);
        },
            /^(about|local|file):/.test(url));
        add('Site Info', 'ic_info.png', showSiteInfo);
        if (!isPrivate)
            add('Add to Home Screen', 'ic_add_home.png', () => {
                const t = activeTab();
                if (!t || !t.url)
                    return;
                if (Brochure.addToHomeScreen(t.url, t.title || displayUrl(t.url)))
                    showMessage('Added to Home Screen');
                else
                    showMessage('Could not add shortcut');
            }, !/^(http|ftp|rtsp|websearch)/.test(url));
        if (!isPrivate) {
            if (url && Brochure.isBookmarked(url))
                add('Edit Bookmark', 'ic_edit_bookmarks.png', editBookmark);
            else
                add('Add Bookmark', 'ic_add_bookmark.png', toggleBookmark,
                    !(url && url !== 'about:blank'));
        }
        add('Reader', 'ic_reader_mode.png', () => { showMessage('Reader is not available yet'); });
        add('Find on Page', 'ic_search.png', showFind);
        add('Forward', 'ic_next.png', () => {
            if (activeId !== null)
                Brochure.goForward(activeId);
        }, !tab?.canGoForward);
        add('Reload', 'ic_reload.png', () => {
            if (activeId !== null)
                Brochure.reload(activeId);
        });
        add('Share', 'ic_share.png', () => {
            const t = activeTab();
            if (!t?.url)
                return;
            if (activeId !== null && Brochure.sharePage)
                Brochure.sharePage(activeId);
            else
                Brochure.share(t.url, t.title || '');
        });
        // "Open in <app>" names the app that handles the URL; the row is
        // disabled (like Forward with no history) when nothing handles it.
        const appLabel = url ? Brochure.resolveAppLabel(url) : '';
        add(`Open in ${appLabel || 'App'}`, 'ic_open.png', () => {
            const t = activeTab();
            if (t?.url)
                Brochure.openInApp(t.url);
        }, !appLabel);
        return items;
    }

    // The stock Site Info is the "security" screen: a title bar plus
    // Identity and Encryption sections (browser.js plugins/screens/security).
    // Android's WebView exposes no certificate data, so the certificate
    // fields use the stock "not supplied" wording.
    function showSiteInfo() {
        const tab = activeTab();
        if (!tab || !tab.url)
            return;
        const secure = /^https:/i.test(tab.url);
        let host = tab.url;
        try {
            host = new URL(tab.url).host;
        } catch (e) { /* keep the full URL */ }
        function section() {
            return create('div', 'securityDetailsSection row-border-bottom default-horizontal-padding');
        }
        function heading(text) {
            return create('div', 'securityDetailsHeading font-size-l', text);
        }
        function secondary(text) {
            return create('div', 'secondary-text font-size-xs', text);
        }
        function detail(text) {
            return create('div', 'securityDetailsText', text);
        }
        openScreen('Security Details', [], list => {
            list.style.background = 'transparent';
            const identity = section();
            identity.appendChild(heading('Identity'));
            identity.appendChild(secondary('You are connected to:'));
            identity.appendChild(detail(host));
            identity.appendChild(secondary('Owned by:'));
            identity.appendChild(detail('Site ownership information is not supplied'));
            identity.appendChild(secondary('Verified by:'));
            identity.appendChild(detail(secure
                ? 'Secure connection (HTTPS)'
                : 'Not secure - this connection is not encrypted'));
            list.appendChild(identity);
            const encryption = section();
            encryption.appendChild(heading('Encryption'));
            encryption.appendChild(detail('Encryption information is not supplied'));
            list.appendChild(encryption);
            const links = section();
            const learn = create('div', 'securityDetailsBlue font-size-l', 'Learn more');
            learn.addEventListener('click', () => {
                showLocalDialog('Learn more',
                    'A secure page (HTTPS) encrypts what you send and receive. '
                        + 'Brochure shows the address and whether the connection is secure; '
                        + 'certificate details are not exposed by the Android WebView.',
                    null, () => { });
            });
            links.appendChild(learn);
            list.appendChild(links);
        });
    }

    function editBookmark() {
        const tab = activeTab();
        if (!tab || !tab.url)
            return;
        showEditBookmark(bookmarkEntry(tab.url)
            || { url: tab.url, title: tab.title || displayUrl(tab.url), tags: '' });
    }

    function bookmarkEntry(url) {
        let found = null;
        readJson(Brochure.getBookmarks(), []).forEach(entry => {
            if (entry.url === url)
                found = entry;
        });
        return found;
    }

    // The stock Add/Edit Bookmark items both open the edit sheet, with the
    // current page prefilled (browser.js edit_bookmark).
    function toggleBookmark() {
        const tab = activeTab();
        if (!tab || !tab.url || tab.url === 'about:blank') {
            showMessage('Nothing to bookmark');
            return;
        }
        showEditBookmark(bookmarkEntry(tab.url)
            || { url: tab.url, title: tab.title || displayUrl(tab.url), tags: '' });
    }


    function toggleOverflowMenu() {
        const container = el.overflowMenu;
        const existing = container.querySelector('.overflow-menu');
        Brochure.log(`overflow menu ${existing ? 'close' : 'open'}`);
        if (existing) {
            existing.classList.remove('show-menu');
            setTimeout(() => { existing.remove(); }, 250);
            setContentOffset(0);
            hideOverlay();
            return;
        }
        if (!el.tabsOverlay.classList.contains('hidden'))
            hideTabs();
        const menu = create('div', 'overflow-menu');
        menu.setAttribute('role', 'menu');
        // The stock overflow menu is a full-height overlay drawn in front of
        // the action bar (z-index:100); .overflow-menu is bottom-packed
        // (-webkit-box-pack:end), so the last entry sits at the bottom edge.
        // Use the live viewport height - no fixed pixel geometry.
        menu.style.height = `${Math.round(window.innerHeight)}px`;
        overflowItems().forEach((item, index) => {
            const row = create('div', `menu-item row-border-bottom${index === 0 ? ' row-border-top' : ''}${item.disabled ? ' disabled' : ''}`);
            row.setAttribute('role', 'menuitem');
            row.tabIndex = 0;
            const contents = create('div', 'menu-item-contents');
            const image = create('img', 'menu-image large-icon horizontal-padding-size-m');
            image.src = `assets/${item.icon}`;
            const label = typeof item.name === 'function' ? item.name() : item.name;
            const text = create('div', 'menu-text end-horizontal-padding-size-m font-size-m', label);
            contents.appendChild(image);
            contents.appendChild(text);
            row.appendChild(contents);
            row.appendChild(create('div', 'menu-item-background accent-colour-shade-background'));
            row.appendChild(create('div', 'menu-item-background inverted-background'));
            row.addEventListener('click', () => {
                if (item.disabled)
                    return;
                Brochure.log(`menu item ${label}`);
                toggleOverflowMenu();
                item.run();
            });
            menu.appendChild(row);
        });
        container.appendChild(menu);
        void menu.offsetHeight;
        // Slide the page by the panel's measured width: the stock CSS makes
        // it 448px at design-unit 8, 560 at 10 and 672 at 12.
        setContentOffset(-Math.round(menu.getBoundingClientRect().width));
        menu.classList.add('show-menu');
        showOverlay();
    }

    // --------------------------------------------------------- context menu

    function showContextMenu(data) {
        Brochure.log(`context menu url=${data.url || '-'} image=${data.isImage ? data.src : '-'}`);
        const items = [];
        function respond(name, action, icon) {
            items.push({ name: name, icon: icon, run: function () { Brochure.contextMenuResponse(action); } });
        }
        if (data.url)
            respond('Open Link', 'OpenLink', 'ic_open_link.png'),
                respond('Open Link in New Tab', 'OpenLinkInNewTab', 'ic_open_link_new_tab.png'),
                respond('Copy Link', 'CopyLink', 'ic_copy_link.png'),
                respond('Save Link', 'SaveLinkAs', 'ic_save_link.png');
        if (data.isImage)
            respond('Save Image', 'SaveImage', 'ic_save_image.png'),
                respond('View Image', 'ViewImage', 'ic_view_image.png'),
                respond('Copy Image Link', 'CopyImageLink', 'ic_copy_link_image.png');
        if (data.editable)
            respond('Cut', 'Cut', 'ic_cut.png'), respond('Copy', 'Copy', 'ic_copy.png'),
                respond('Paste', 'Paste', 'ic_paste.png'), respond('Select All', 'SelectAll', 'ic_select_all_text.png');
        else if (data.selection)
            respond('Copy', 'Copy', 'ic_copy.png'), respond('Select All', 'SelectAll', 'ic_select_all_text.png');
        else
            respond('Select All', 'SelectAll', 'ic_select_all_text.png');
        items.push({ name: 'Cancel', run: function () { } });
        showMenuItems(items);
    }

    // Stock-style context menu rows for any list of {name, icon, run}.
    function showMenuItems(items) {
        const menu = el.contextMenu;
        const inner = $('contextMenuInnerScrollContainer');
        inner.innerHTML = '';
        items.forEach(item => {
            const row = create('div', 'row-border-bottom contextMenuItemContainer menu-item');
            row.setAttribute('role', 'menuitem');
            row.setAttribute('aria-label', item.name);
            row.tabIndex = 0;
            const contents = create('div', 'contextMenuItem');
            if (item.icon) {
                const image = create('img', 'large-icon');
                image.src = `assets/${item.icon}`;
                contents.appendChild(image);
            }
            contents.appendChild(create('div',
                'contextMenuItemText right-horizontal-margin-size-m font-size-m', item.name));
            row.appendChild(contents);
            row.appendChild(create('div', 'menu-item-background accent-colour-shade-background'));
            row.appendChild(create('div', 'menu-item-background inverted-background'));
            row.addEventListener('click', () => {
                hideContextMenu();
                item.run();
            });
            inner.appendChild(row);
        });
        menu.classList.add('showFullContextMenu');
        showOverlay();
    }

    function hideContextMenu() {
        el.contextMenu.classList.remove('showFullContextMenu');
        hideOverlay();
    }

    // -------------------------------------------------------------- dialogs

    // The dialog's own finish() while one is open, so Back can dismiss it.
    let currentDialogFinish = null;
    // Set once the address editing handlers are bound (the event dispatcher
    // is top-level, the handlers live inside bind()).
    let suggestionsHandler = null;

    function showScriptDialog(data) {
        Brochure.log(`dialog ${data.type} handle=${data.handle}`);
        const panel = el.dialogPanel;
        const dialog = el.dialog;
        panel.innerHTML = '';
        // Stock dialog structure (browser.js showDialog + dialog CSS):
        // padded content container with titlebar and content, then the
        // button strip.
        const container = create('div', 'dialog-content-container');
        container.appendChild(create('div', 'dialog-titlebar font-size-l font-weight-medium', title));
        const content = create('div', 'dialog-content');
        if (message)
            content.appendChild(document.createTextNode(message));
        container.appendChild(content);
        let input = null;
        if (data.type === 'prompt') {
            const inputContainer = create('div', 'dialog-input-container');
            input = create('input', 'dialog-input');
            input.type = 'search';
            input.value = data.defaultValue || '';
            inputContainer.appendChild(input);
            container.appendChild(inputContainer);
        }
        panel.appendChild(container);
        const buttons = create('div', 'dialog-buttons');
        function finish(accepted) {
            dialog.classList.add('dialog-hidden');
            panel.classList.add('dialog-panel-hidden');
            hideOverlay();
            currentDialogFinish = null;
            Brochure.dialogResponse(data.handle, accepted, input ? input.value : '');
        }
        currentDialogFinish = finish;
        if (data.type !== 'alert') {
            const cancel = create('button', 'dialog-button', 'Cancel');
            cancel.addEventListener('click', () => { finish(false); });
            buttons.appendChild(cancel);
        }
        const accept = create('button', 'dialog-button', data.type === 'alert' ? 'OK' : 'OK');
        accept.addEventListener('click', () => { finish(true); });
        buttons.appendChild(accept);
        panel.appendChild(buttons);

        dialog.classList.remove('dialog-hidden');
        panel.classList.remove('dialog-panel-hidden');
        showOverlay();
    }

    // ---------------------------------------------------------------- tabs UI

    function renderTabs() {
        el.tabCounter.textContent = String(tabs.length);
        el.tabCounter.classList.toggle('hidden', tabs.length < 2);
        if (el.tabsScroll)
            buildTabRows();
    }

    function toggleTabs() {
        if (el.tabsOverlay.classList.contains('hidden'))
            showTabs();
        else
            hideTabs();
    }

    function showTabs() {
        Brochure.log(`tabs overlay open count=${tabs.length}`);
        if (el.overflowMenu.querySelector('.overflow-menu'))
            toggleOverflowMenu();
        el.tabsOverlay.classList.remove('hidden');
        el.navBar.classList.add('brochure-tab-menu');
        // The panel width is a ratio of the screen; the slide distance is its
        // measured width, so the same code works on any screen size.
        const panelWidth = Math.round(el.tabsPanel.getBoundingClientRect().width);
        if (panelWidth > 0) {
            document.documentElement.style.setProperty('--brochure-tab-width', `${panelWidth}px`);
            setContentOffset(panelWidth);
        }
        void el.tabsOverlay.offsetHeight;
        el.tabsOverlay.classList.add('show');
        buildTabRows();
        if (document.activeElement?.blur)
            document.activeElement.blur();
        showOverlay();
    }

    function hideTabs() {
        Brochure.log('tabs overlay close');
        setContentOffset(0);
        el.tabsOverlay.classList.remove('show');
        el.navBar.classList.remove('brochure-tab-menu');
        setTimeout(() => {
            if (!el.tabsOverlay.classList.contains('show'))
                el.tabsOverlay.classList.add('hidden');
        }, 300);
        hideOverlay();
    }

    function tabbarOptionRow(icon, label, shortcut, run) {
        const row = create('div', 'brochure-tb-row');
        const image = create('div', 'brochure-tb-icon');
        image.style.backgroundImage = `url('assets/${icon}')`;
        row.appendChild(image);
        row.appendChild(create('div', 'brochure-tb-text font-size-primary', label));
        if (shortcut)
            row.appendChild(create('div', 'brochure-tb-shortcut', shortcut));
        row.addEventListener('click', () => {
            Brochure.log(`tabbar option ${label}`);
            hideTabs();
            run();
        });
        return row;
    }

    let tabRowsSignature = null;

    function buildTabRows() {
        const list = el.tabsScroll;
        if (!list)
            return;
        // Rebuilding the rows is the expensive part of opening the menu;
        // skip it when the rendered content would be identical.
        const signature = tabs.map(tab => {
            return `${tab.id}|${tab.title || ''}|${tab.url || ''}|${tab.id === activeId}`;
        }).join(';');
        if (signature === tabRowsSignature)
            return;
        tabRowsSignature = signature;
        list.innerHTML = '';
        // The stock tabbar's fixed rows, then the open tabs.  A spacer keeps
        // the rows bottom-aligned like the stock panel.
        list.appendChild(create('div', 'brochure-tb-spacer'));
        list.appendChild(tabbarOptionRow('ic_bookmarks.png', 'Bookmarks', 'K', showBookmarks));
        list.appendChild(tabbarOptionRow('ic_history.png', 'History', 'H', showHistory));
        list.appendChild(tabbarOptionRow('ic_private_browsing_glasses.png', 'Private Browsing', '', () => {
            newTab(null, true);
        }));
        list.appendChild(tabbarOptionRow('ic_add_tab.png', 'New Tab', 'W', () => { newTab(null); }));
        tabs.forEach(tab => {
            const row = create('div', `brochure-tb-row brochure-tb-tab${tab.id === activeId ? ' brochure-tb-selected' : ''}`);
            if (tab.id === activeId)
                row.style.background = '#0092CC';
            row.appendChild(create('div', 'brochure-tb-tab-image'));
            const text = create('div', 'brochure-tb-tab-text');
            const empty = !tab.url || tab.url === 'about:blank';
            const title = empty || !tab.title || tab.title === 'about:blank' ? 'New Tab Page' : tab.title;
            text.appendChild(create('div', 'brochure-tb-title', title));
            if (!empty)
                text.appendChild(create('div', 'brochure-tb-url', displayUrl(tab.url)));
            row.appendChild(text);
            const close = create('div', 'brochure-tb-close');
            close.addEventListener('click', event => {
                event.stopPropagation();
                closeTab(tab.id);
            });
            row.appendChild(close);
            row.addEventListener('click', () => {
                selectTab(tab.id);
                hideTabs();
            });
            list.appendChild(row);
        });
        list.appendChild(create('div', 'brochure-tb-spacer'));
    }

    function removeTabRow() {
        renderTabs();
    }

    function openPopupTab() {
        const id = Brochure.createTab();
        tabs.push({ id: id, url: '', title: '', canGoBack: false, canGoForward: false });
        selectTab(id);
        renderTabs();
    }

    // ----------------------------------------------------------- find on page

    function findOpen() {
        return el.findOnPage && !el.findOnPage.classList.contains('hidden')
            && !el.findOnPage.classList.contains('removed')
            && !el.findOnPage.classList.contains('offscreenTop');
    }

    let findStatus = null;

    function closeFind() {
        const input = el.findOnPage.querySelector('.find-input');
        if (input)
            input.blur();
        Brochure.showKeyboard(false);
        el.findOnPage.classList.add('offscreenTop');
        if (activeId !== null)
            Brochure.clearFind(activeId);
        if (findStatus)
            findStatus.textContent = '';
    }

    function showFind() {
        el.findOnPage.classList.remove('hidden', 'offscreenTop', 'removed');
        const container = el.findOnPage.querySelector('.find-input-container');
        if (!findStatus && container) {
            findStatus = create('div', 'find-status secondary-text font-size-s');
            container.appendChild(findStatus);
        }
        if (findStatus)
            findStatus.textContent = '';
        const input = el.findOnPage.querySelector('.find-input');
        if (input) {
            input.value = '';
            input.focus();
        }
        el.findOnPage.querySelector('.cancel-button').onclick = closeFind;
    }

    function onFindResult(data) {
        if (!findOpen() || data.id !== activeId || !findStatus)
            return;
        // WebView reports the active match 0-based; show it 1-based.
        findStatus.textContent = data.matches ? `${data.active + 1}/${data.matches}` : 'No matches';
    }

    // ------------------------------------------------------------- data

    function readJson(text, fallback) {
        try {
            return JSON.parse(text || '');
        } catch (e) {
            return fallback;
        }
    }

    function readSettings() {
        return readJson(Brochure.getSettings(), {});
    }

    // -------------------------------------------------------- start page

    /**
     * Rebuilds the start page tiles from the bookmark / frecent store.
     * BB10's new tab page is a 3-column grid of 234px tiles (Classic).
     */
    // Select Items mode on the start page (the stock overflow's selection
    // more screen): tiles become checkable and a bar offers select all and
    // delete.  Deleting removes the URL from history.
    let selecting = false;
    let selectedUrls = {};
    let startRecent = [];

    function selectionCount() {
        return Object.keys(selectedUrls).length;
    }

    function startSelection() {
        selecting = true;
        selectedUrls = {};
        refreshStartPage();
    }

    function exitSelection() {
        selecting = false;
        selectedUrls = {};
        refreshStartPage();
    }

    function toggleSelected(url) {
        if (selectedUrls[url])
            delete selectedUrls[url];
        else
            selectedUrls[url] = true;
        refreshStartPage();
    }

    function selectAllRecent() {
        startRecent.forEach(entry => { selectedUrls[entry.url] = true; });
        refreshStartPage();
    }

    function deleteSelected() {
        const urls = Object.keys(selectedUrls);
        if (!urls.length)
            return;
        urls.forEach(url => { Brochure.deleteHistoryUrl(url); });
        selecting = false;
        selectedUrls = {};
        refreshStartPage();
    }

    function renderSelectionBar() {
        const bar = el.selectBar;
        if (!bar)
            return;
        bar.innerHTML = '';
        if (!selecting) {
            bar.classList.add('hidden');
            return;
        }
        bar.classList.remove('hidden');
        const count = selectionCount();
        const cancel = create('div', 'brochure-select-action font-size-m', 'Cancel');
        cancel.addEventListener('click', exitSelection);
        const title = create('div', 'brochure-select-title font-size-m',
            `Select Items${count ? ` (${count})` : ''}`);
        const all = create('div', 'brochure-select-action font-size-m', 'Select All');
        all.addEventListener('click', selectAllRecent);
        const del = create('div', `brochure-select-action font-size-m${count ? '' : ' disabled'}`, 'Delete');
        del.addEventListener('click', deleteSelected);
        bar.appendChild(cancel);
        bar.appendChild(title);
        bar.appendChild(all);
        bar.appendChild(del);
    }

    function refreshStartPage() {
        if (!el.startGrid)
            return;
        const data = readJson(Brochure.getStartPageData(), {});
        startRecent = (data.recent || []).slice(0, 8);
        renderSelectionBar();
        el.startGrid.innerHTML = '';
        // Recently visited sites, like the stock new tab page.  Favourites
        // and pinned sites will be an option on top of this later.
        startRecent.forEach(entry => {
            const tile = buildTile({
                title: entry.title || displayUrl(entry.url),
                subtitle: displayUrl(entry.url),
                icon: 'av_default_web_grid_dark.png',
                onTap: function () {
                    if (selecting) {
                        toggleSelected(entry.url);
                    } else if (activeId !== null) {
                        Brochure.loadUrl(activeId, entry.url);
                    }
                }
            });
            if (selecting) {
                tile.classList.add('brochure-selecting');
                if (selectedUrls[entry.url])
                    tile.classList.add('gridItemChecked');
            }
            el.startGrid.appendChild(tile);
        });
    }

    function buildTile(item) {
        const tile = create('div', 'new-tab-page gridItemGeneric start-horizontal-margin-size-s');
        tile.setAttribute('role', 'listitem');
        tile.tabIndex = 0;
        const outer = create('div', 'gridItemOuter');
        const contents = create('div', 'gridItemContents');
        const icon = create('div', 'gridItemIconDiv');
        icon.style.backgroundImage = `url('assets/${item.icon}')`;
        contents.appendChild(icon);
        contents.appendChild(create('div', 'gridItemBackground accent-colour-highlight-background'));
        contents.appendChild(create('div', 'gridItemBackground background gridItemBackgroundOverlay'));
        contents.appendChild(create('div', 'gridItemBackground focusOverlay'));
        contents.appendChild(create('div', 'gridItemBackground gridItemCheckmark'));
        contents.appendChild(create('div', 'gridItemOverlay'));
        const text = create('div', 'gridItemTextDiv bottom-margin-size-m');
        text.appendChild(create('div', 'horizontal-margin-size-m font-size-xs font-weight-medium', item.title));
        if (item.subtitle)
            text.appendChild(create('div', 'horizontal-margin-size-m font-size-xxs', item.subtitle));
        contents.appendChild(text);
        outer.appendChild(contents);
        tile.appendChild(outer);
        tile.addEventListener('click', item.onTap);
        return tile;
    }

    // ------------------------------------------------------------ screens

    let screenNode = null;
    let screenRebuild = null;

    function emptyMessage(text) {
        return create('div', 'brochure-empty font-size-m', text);
    }

    function groupHeader(text) {
        return create('div', 'brochure-group-head font-size-s', text);
    }

    function screenRow(options) {
        const row = create('div', 'listItemGeneric row-border-bottom');
        // Stock structure: the icon lives inside .listItemContents, which is
        // absolutely positioned over the row; the text div then fills the
        // remaining width.  With the icon as a sibling the text overlaps it.
        const contents = create('div', 'listItemContents');
        const icon = create('div', 'listItemIconDiv large-icon-background');
        if (options.iconStyle)
            icon.style.cssText = options.iconStyle;
        else
            icon.style.backgroundImage = `url('assets/${options.icon || 'cs_default_web.png'}')`;
        contents.appendChild(icon);
        const text = create('div', 'listItemTextDiv');
        text.appendChild(create('div', 'list-item-title font-size-m', options.title || ''));
        if (options.description) {
            const description = create('div', 'listItemDescriptionContainer');
            description.appendChild(create('div', 'list-item-description font-size-s', options.description));
            text.appendChild(description);
        }
        contents.appendChild(text);
        if (options.toggle !== undefined) {
            const toggle = create('div', `toggle-track${options.toggle ? ' toggle-selected soft-accent-colour-background' : ''}`);
            toggle.appendChild(create('div', 'toggle-aura'));
            const handle = create('div', 'toggle-handle');
            handle.appendChild(create('div', 'toggle-inner-handle'));
            handle.appendChild(create('div', 'toggle-symbol'));
            toggle.appendChild(handle);
            contents.appendChild(toggle);
        }
        row.appendChild(contents);
        if (options.actionText) {
            contents.classList.add('brochure-row-has-action');
            const action = create('div', 'brochure-row-action font-size-s', options.actionText);
            action.addEventListener('click', event => {
                event.stopPropagation();
                options.onAction();
            });
            row.appendChild(action);
        }
        row.appendChild(create('div', 'listItemBackground accent-colour-shade-background'));
        row.addEventListener('click', options.onTap || (() => { }));
        if (options.onHold)
            bindHold(row, options.onHold);
        return row;
    }

    // Long press on a list row (the stock bookmark list opens a context menu
    // on hold).  The click that follows a hold is swallowed.
    // A hold that opens a menu also produces a click on release; swallow it
    // so it cannot activate the row that just appeared under the finger.
    let holdGuardUntil = 0;
    let holdGuardInstalled = false;

    function bindHold(element, handler) {
        let timer = null;
        let held = false;
        let startX = 0, startY = 0;
        if (!holdGuardInstalled) {
            holdGuardInstalled = true;
            document.addEventListener('click', event => {
                if (Date.now() < holdGuardUntil) {
                    event.stopPropagation();
                    event.preventDefault();
                }
            }, true);
        }
        function cancel() {
            if (timer !== null)
                clearTimeout(timer);
            timer = null;
        }
        function start(x, y) {
            held = false;
            cancel();
            startX = x;
            startY = y;
            timer = setTimeout(() => {
                timer = null;
                held = true;
                holdGuardUntil = Date.now() + 600;
                handler();
            }, 500);
        }
        // Small finger jitter should not cancel a hold; a real scroll should.
        function move(x, y) {
            if (Math.abs(x - startX) > 10 || Math.abs(y - startY) > 10)
                cancel();
        }
        element.addEventListener('touchstart', event => {
            const touch = event.touches[0];
            if (touch)
                start(touch.clientX, touch.clientY);
        });
        element.addEventListener('touchmove', event => {
            const touch = event.touches[0];
            if (touch)
                move(touch.clientX, touch.clientY);
        });
        element.addEventListener('touchend', cancel);
        element.addEventListener('touchcancel', cancel);
        element.addEventListener('mousedown', event => {
            start(event.clientX, event.clientY);
        });
        element.addEventListener('mousemove', event => {
            move(event.clientX, event.clientY);
        });
        element.addEventListener('mouseup', cancel);
        element.addEventListener('mouseleave', cancel);
        element.addEventListener('click', event => {
            if (!held)
                return;
            held = false;
            event.stopPropagation();
            event.preventDefault();
        }, true);
    }

    function openScreen(title, actions, buildRows) {
        closeScreen();
        const panel = create('div', 'brochure-screen dark');
        const head = create('div', 'brochure-screen-head');
        const back = create('div', 'brochure-screen-back');
        const backIcon = create('img', 'brochure-screen-back-icon');
        backIcon.src = 'assets/ic_previous.png';
        back.appendChild(backIcon);
        back.addEventListener('click', closeScreen);
        head.appendChild(back);
        head.appendChild(create('div', 'brochure-screen-title font-size-l', title));
        const right = create('div', 'brochure-screen-action');
        (actions || []).forEach(entry => {
            const button = create('div', 'brochure-screen-action-text font-size-m', entry.name);
            button.addEventListener('click', entry.run);
            right.appendChild(button);
        });
        head.appendChild(right);
        panel.appendChild(head);
        const list = create('div', 'brochure-screen-list');
        panel.appendChild(list);
        screenRebuild = () => {
            list.innerHTML = '';
            buildRows(list);
        };
        screenRebuild();
        document.body.appendChild(panel);
        screenNode = panel;
        Brochure.log(`screen open ${title}`);
        showOverlay();
    }

    function closeScreen() {
        if (!screenNode)
            return;
        screenNode.remove();
        screenNode = null;
        screenRebuild = null;
        Brochure.log('screen close');
        refreshStartPage();
        hideOverlay();
    }

    function openUrlFromChrome(url) {
        closeScreen();
        if (activeId !== null)
            Brochure.loadUrl(activeId, url);
    }

    function bookmarkIconStyle(entry) {
        // Stock bookmark rows: default bookmark image, with the lock badge
        // over it for https addresses (browser.js bookmark_list).
        const layers = [];
        if (/^https:/i.test(entry.url || ''))
            layers.push("url('assets/ic_lock_badge.png') top right / 25% no-repeat");
        layers.push("url('assets/av_default_bookmark_list_dark.png') center / contain no-repeat");
        return `background:${layers.join(',')};`;
    }

    function bookmarkDescription(entry) {
        const tags = (entry.tags || '').split(',').map(tag => {
            return tag.replace(/^\s+|\s+$/g, '');
        }).filter(tag => { return tag.length; });
        return tags.length ? `Tags: ${tags.join(', ')}` : entry.url;
    }

    function showBookmarks() {
        let query = '';
        openScreen('Bookmarks', [], list => {
            list.style.background = 'transparent';
            const entries = readJson(Brochure.getBookmarks(), []);
            const searchRow = create('div', 'brochure-bm-search dark');
            const input = create('input');
            input.type = 'search';
            input.placeholder = 'Search bookmarks';
            input.setAttribute('aria-label', 'Search bookmarks');
            searchRow.appendChild(input);
            list.appendChild(searchRow);
            const rows = [];
            entries.forEach(entry => {
                const row = screenRow({
                    iconStyle: bookmarkIconStyle(entry),
                    title: entry.title || entry.url,
                    description: bookmarkDescription(entry),
                    onHold: function () { showBookmarkMenu(entry); },
                    onTap: function () { openUrlFromChrome(entry.url); }
                });
                rows.push({
                    row: row,
                    text: (`${entry.title || ''} ${entry.url || ''} ${entry.tags || ''}`)
                        .toLowerCase()
                });
                list.appendChild(row);
            });
            const empty = create('div', 'brochure-empty font-size-m');
            list.appendChild(empty);
            function update() {
                let visible = 0;
                rows.forEach(row => {
                    const show = !query || row.text.indexOf(query) >= 0;
                    row.row.style.display = show ? '' : 'none';
                    if (show)
                        visible++;
                });
                empty.textContent = !rows.length
                    ? 'No bookmarks. After you add bookmarks, they will be located here.'
                    : (visible ? '' : 'No results');
            }
            input.addEventListener('input', () => {
                query = input.value.replace(/^\s+|\s+$/g, '').toLowerCase();
                update();
            });
            update();
        });
    }

    function showBookmarkMenu(entry) {
        showMenuItems([
            {
                name: 'Open in New Tab', icon: 'ic_open_link_new_tab.png', run: function () {
                    newTab(entry.url);
                }
            },
            {
                name: 'Copy Link', icon: 'ic_copy_link.png', run: function () {
                    if (Brochure.copyText)
                        Brochure.copyText(entry.url);
                    showMessage('Link copied');
                }
            },
            {
                name: 'Edit Bookmark', icon: 'ic_edit_bookmarks.png', run: function () {
                    showEditBookmark(entry);
                }
            },
            {
                name: 'Delete', icon: 'ic_delete.png', run: function () {
                    Brochure.removeBookmark(entry.url);
                    refreshStartPage();
                    showMessage('Bookmark Deleted');
                    if (screenRebuild)
                        screenRebuild();
                }
            }
        ]);
    }

    // Stock edit_bookmark sheet: title / address / tags, Save and Cancel.
    function showEditBookmark(entry) {
        const originalUrl = entry.url || '';
        let saveAction = null;
        openScreen(originalUrl && bookmarkEntry(originalUrl) ? 'Edit Bookmark' : 'Add Bookmark',
            [{ name: 'Save', run: function () { if (saveAction) saveAction(); } }],
            list => {
                list.style.background = 'transparent';
                const form = create('div', 'brochure-bm-form dark');
                const title = formField(form, 'Title', entry.title || '', 'Enter Bookmark Title');
                const url = formField(form, 'URL', originalUrl, 'Bookmark Address');
                const tags = formField(form, 'Tags', entry.tags || '', 'Add tags');
                form.appendChild(create('div', 'brochure-bm-hint font-size-xs',
                    'No tags for this bookmark. Separate tags with commas.'));
                list.appendChild(form);

                function formField(parent, label, value, placeholder) {
                    const field = create('div', 'brochure-bm-field');
                    field.appendChild(create('div', 'brochure-bm-label font-size-s', label));
                    const input = create('input');
                    input.type = 'text';
                    input.placeholder = placeholder;
                    input.value = value;
                    field.appendChild(input);
                    parent.appendChild(field);
                    return { field: field, input: input };
                }

                function error(field, text) {
                    const existing = field.field.querySelector('.brochure-bm-error');
                    if (existing)
                        existing.remove();
                    if (text)
                        field.field.appendChild(create('div', 'brochure-bm-error font-size-xs', text));
                }

                function save() {
                    const newTitle = title.input.value.replace(/^\s+|\s+$/g, '');
                    const newUrl = url.input.value.replace(/^\s+|\s+$/g, '');
                    const newTags = tags.input.value.replace(/^\s+|\s+$/g, '');
                    let bad = false;
                    error(title, newTitle ? null : 'Please enter a title');
                    error(url, null);
                    if (!newUrl) {
                        error(url, 'Please enter a valid address');
                        bad = true;
                    } else if (newUrl !== originalUrl && Brochure.isBookmarked(newUrl)) {
                        error(url, 'This address is already bookmarked');
                        bad = true;
                    }
                    if (!newTitle || bad)
                        return;
                    if (originalUrl && originalUrl !== newUrl)
                        Brochure.removeBookmark(originalUrl);
                    Brochure.addBookmark(newUrl, newTitle, newTags);
                    refreshStartPage();
                    closeScreen();
                }
                saveAction = save;
            });
    }

    function showHistory() {
        openScreen('History', [{
            name: 'Clear',
            run: function () {
                showLocalDialog('Clear History', 'Delete all browsing history?', null, accepted => {
                    if (!accepted) return;
                    Brochure.clearHistory();
                    if (screenRebuild) screenRebuild();
                });
            }
        }], list => {
            const entries = readJson(Brochure.getHistory(), []);
            if (!entries.length) {
                list.appendChild(emptyMessage('No history'));
                return;
            }
            entries.forEach(entry => {
                const when = new Date(entry.visited);
                list.appendChild(screenRow({
                    icon: 'ic_history.png',
                    title: entry.title || displayUrl(entry.url),
                    description: `${entry.url}  -  ${when.toLocaleDateString()} ${when.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })}`,
                    actionText: 'Delete',
                    onAction: function () {
                        Brochure.deleteHistoryEntry(entry.id);
                        if (screenRebuild) screenRebuild();
                    },
                    onTap: function () { openUrlFromChrome(entry.url); }
                }));
            });
        });
    }

    const SEARCH_ENGINES = ['google', 'duckduckgo', 'bing'];

    function engineName(engine) {
        if (engine === 'duckduckgo') return 'DuckDuckGo';
        if (engine === 'bing') return 'Bing';
        return 'Google';
    }

    function showSettings() {
        openScreen('Settings', [], list => {
            const settings = readSettings();
            list.appendChild(groupHeader('General'));
            list.appendChild(screenRow({
                icon: 'ic_search.png',
                title: 'Search Engine',
                description: engineName(settings.search_engine),
                onTap: function () {
                    Brochure.log('settings tap search-engine');
                    const next = SEARCH_ENGINES[(SEARCH_ENGINES.indexOf(settings.search_engine) + 1) % SEARCH_ENGINES.length];
                    Brochure.setSetting('search_engine', next);
                    settings.search_engine = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_search.png',
                title: 'Suggestion Provider',
                description: settings.suggestion_provider
                    ? engineName(settings.suggestion_provider)
                    : 'Same as Search Engine',
                onTap: () => {
                    const providers = ['', 'google', 'duckduckgo', 'bing'];
                    const next = providers[(providers.indexOf(settings.suggestion_provider || '') + 1)
                        % providers.length];
                    Brochure.setSetting('suggestion_provider', next);
                    settings.suggestion_provider = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_home.png',
                title: 'Homepage',
                description: settings.homepage || 'Start Page',
                onTap: function () {
                    Brochure.log('settings tap homepage');
                    showLocalDialog('Homepage', 'Leave empty for the start page.', settings.homepage || '', (accepted, value) => {
                        if (!accepted) return;
                        Brochure.setSetting('homepage', value.replace(/^\s+|\s+$/g, ''));
                        if (screenRebuild) screenRebuild();
                    });
                }
            }));
            list.appendChild(groupHeader('Tabs'));
            list.appendChild(screenRow({
                icon: 'ic_tab.png',
                title: 'Pause Background Tabs',
                toggle: settings.pause_tabs !== 'false',
                onTap: function () {
                    Brochure.log('settings tap pause-tabs');
                    const next = settings.pause_tabs === 'false' ? 'true' : 'false';
                    Brochure.setSetting('pause_tabs', next);
                    settings.pause_tabs = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(groupHeader('Browser'));
            list.appendChild(screenRow({
                icon: 'ic_view_grid.png',
                title: 'Desktop Mode',
                toggle: settings.desktop_mode === 'true',
                onTap: () => {
                    const next = settings.desktop_mode === 'true' ? 'false' : 'true';
                    Brochure.setDesktopMode(next === 'true');
                    settings.desktop_mode = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_share.png',
                title: 'Share Screenshots',
                toggle: settings.share_screenshot === 'true',
                onTap: () => {
                    const next = settings.share_screenshot === 'true' ? 'false' : 'true';
                    Brochure.setSetting('share_screenshot', next);
                    settings.share_screenshot = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_reader_mode.png',
                title: 'Enable JavaScript',
                toggle: settings.page_javascript !== 'false',
                onTap: () => {
                    const next = settings.page_javascript === 'false' ? 'true' : 'false';
                    Brochure.setPageJavascript(next === 'true');
                    settings.page_javascript = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(groupHeader('Privacy'));
            list.appendChild(screenRow({
                icon: 'ic_bookmarks.png',
                title: 'Accept Cookies',
                toggle: settings.accept_cookies !== 'false',
                onTap: () => {
                    const next = settings.accept_cookies === 'false' ? 'true' : 'false';
                    Brochure.setAcceptCookies(next === 'true');
                    settings.accept_cookies = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_go_to.png',
                title: 'Location',
                toggle: settings.location !== 'false',
                onTap: () => {
                    const next = settings.location === 'false' ? 'true' : 'false';
                    Brochure.setSetting('location', next);
                    settings.location = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_delete.png',
                title: 'Clear Cookies',
                onTap: () => {
                    Brochure.clearCookies();
                    showMessage('Cookies cleared');
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_private_browsing_glasses.png',
                title: 'Do Not Track',
                toggle: settings.do_not_track === 'true',
                onTap: () => {
                    const next = settings.do_not_track === 'true' ? 'false' : 'true';
                    Brochure.setSetting('do_not_track', next);
                    settings.do_not_track = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_lock_badge.png',
                title: 'Look Lock',
                toggle: settings.look_lock === 'true',
                onTap: () => {
                    const next = settings.look_lock === 'true' ? 'false' : 'true';
                    Brochure.setLookLock(next === 'true');
                    settings.look_lock = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_history.png',
                title: 'Remember History',
                toggle: settings.save_history === 'true',
                onTap: function () {
                    Brochure.log('settings tap save-history');
                    const next = settings.save_history === 'true' ? 'false' : 'true';
                    Brochure.setSetting('save_history', next);
                    settings.save_history = next;
                    if (screenRebuild) screenRebuild();
                }
            }));
            list.appendChild(screenRow({
                icon: 'ic_delete.png',
                title: 'Clear History',
                onTap: function () {
                    Brochure.log('settings tap clear-history');
                    showLocalDialog('Clear History', 'Delete all browsing history?', null, accepted => {
                        if (accepted)
                            Brochure.clearHistory();
                    });
                }
            }));
            list.appendChild(groupHeader('About'));
            list.appendChild(screenRow({
                icon: 'ic_info.png',
                title: 'About Brochure',
                description: 'Version 1.0',
                onTap: function () {
                    showLocalDialog('About Brochure', 'Brochure 1.0\nBlackBerry 10 browser chrome for Android.', null, () => { });
                }
            }));
        });
    }

    /** BB10-style modal with an optional text input, entirely in the chrome. */
    function showLocalDialog(title, message, inputValue, onFinish, labels) {
        const panel = el.dialogPanel;
        panel.innerHTML = '';
        // Stock dialog structure (browser.js showDialog + dialog CSS):
        // padded content container with titlebar and content, then the
        // button strip.
        const container = create('div', 'dialog-content-container');
        container.appendChild(create('div', 'dialog-titlebar font-size-l font-weight-medium', title));
        const content = create('div', 'dialog-content');
        if (message)
            content.appendChild(document.createTextNode(message));
        container.appendChild(content);
        let input = null;
        if (inputValue !== null && inputValue !== undefined) {
            const inputContainer = create('div', 'dialog-input-container');
            input = create('input', 'dialog-input');
            input.type = 'search';
            input.value = inputValue;
            inputContainer.appendChild(input);
            container.appendChild(inputContainer);
        }
        panel.appendChild(container);
        const buttons = create('div', 'dialog-buttons');
        function finish(accepted) {
            el.dialog.classList.add('dialog-hidden');
            panel.classList.add('dialog-panel-hidden');
            hideOverlay();
            currentDialogFinish = null;
            onFinish(accepted, input ? input.value : '');
        }
        currentDialogFinish = finish;
        const cancel = create('button', 'dialog-button', labels?.cancel || 'Cancel');
        cancel.addEventListener('click', () => { finish(false); });
        buttons.appendChild(cancel);
        const accept = create('button', 'dialog-button', labels?.accept || 'OK');
        accept.addEventListener('click', () => { finish(true); });
        buttons.appendChild(accept);
        panel.appendChild(buttons);
        el.dialog.classList.remove('dialog-hidden');
        panel.classList.remove('dialog-panel-hidden');
        showOverlay();
        setTimeout(() => {
            const r = accept.getBoundingClientRect();
            Brochure.log(`dialog ok at ${Math.round(r.left + r.width / 2)},${Math.round(r.top + r.height / 2)}`);
        }, 100);
        if (input)
            setTimeout(() => { input.focus(); }, 0);
    }

    // ------------------------------------------------- downloads/ssl/auth

    function downloadStatus(item) {
        // DownloadManager status codes: 1 pending, 2 running, 4 paused,
        // 8 successful, 16 failed.
        switch (item.status) {
            case 8: return 'Complete';
            case 16: return 'Failed';
            case 4: return 'Paused';
            case 2: return item.size > 0
                ? `Downloading ${Math.round(item.downloaded * 100 / item.size)}%`
                : 'Downloading';
            default: return 'Waiting';
        }
    }

    function showDownloads() {
        openScreen('Downloads', [], list => {
            const items = readJson(Brochure.getDownloads(), []);
            if (!items.length) {
                list.appendChild(emptyMessage('No downloads'));
                return;
            }
            items.forEach(item => list.appendChild(screenRow({
                icon: 'ic_downloads.png',
                title: item.title || 'Download',
                description: downloadStatus(item),
                actionText: 'Delete',
                onAction: () => {
                    Brochure.removeDownload(item.id);
                    if (screenRebuild) screenRebuild();
                },
                onTap: () => Brochure.openDownload(item.id)
            })));
        });
    }

    function onDownloadRequest(data) {
        showLocalDialog('Download', `Download ${data.filename}?`, null, accepted => {
            if (accepted)
                Brochure.downloadFile(data.url, data.contentDisposition, data.mimetype);
        }, { accept: 'Download' });
    }

    function onSslError(data) {
        showLocalDialog('Security Warning',
            `There is a problem with the security certificate for this site. ${data.reason || ''} Continue anyway?`,
            null, accepted => Brochure.sslResponse(data.id, accepted),
            { accept: 'Continue' });
    }

    // Stock-style sign-in dialog with username and password.
    function onHttpAuth(data) {
        const panel = el.dialogPanel;
        panel.innerHTML = '';
        const container = create('div', 'dialog-content-container');
        container.appendChild(create('div', 'dialog-titlebar font-size-l font-weight-medium', 'Sign In'));
        const content = create('div', 'dialog-content');
        content.appendChild(document.createTextNode(
            `${data.host || 'This site'} requires a username and password.`));
        container.appendChild(content);
        const inputContainer = create('div', 'dialog-input-container');
        const username = create('input', 'dialog-input');
        username.type = 'text';
        username.setAttribute('placeholder', 'Username');
        const password = create('input', 'dialog-input');
        password.type = 'password';
        password.setAttribute('placeholder', 'Password');
        inputContainer.appendChild(username);
        inputContainer.appendChild(password);
        container.appendChild(inputContainer);
        panel.appendChild(container);
        const buttons = create('div', 'dialog-buttons');
        function finish(login) {
            el.dialog.classList.add('dialog-hidden');
            panel.classList.add('dialog-panel-hidden');
            hideOverlay();
            currentDialogFinish = null;
            Brochure.httpAuthResponse(data.id, username.value, password.value, login);
        }
        currentDialogFinish = finish;
        const cancel = create('button', 'dialog-button', 'Cancel');
        cancel.addEventListener('click', () => finish(false));
        buttons.appendChild(cancel);
        const accept = create('button', 'dialog-button', 'Sign In');
        accept.addEventListener('click', () => finish(true));
        buttons.appendChild(accept);
        panel.appendChild(buttons);
        el.dialog.classList.remove('dialog-hidden');
        panel.classList.remove('dialog-panel-hidden');
        showOverlay();
        setTimeout(() => username.focus(), 0);
    }

    // ---------------------------------------------------------------- misc

    let messageTimer = null;
    function showMessage(text) {
        el.infoBar.textContent = text;
        el.infoBar.style.opacity = '1';
        clearTimeout(messageTimer);
        messageTimer = setTimeout(() => { el.infoBar.style.opacity = '0'; }, 2500);
    }

    function bind() {
        el.back.addEventListener('click', () => {
            if (screenNode) {
                closeScreen();
                return;
            }
            if (activeId !== null) Brochure.goBack(activeId);
        });
        // browser.js: the cancel button exits editing (its b() blurs the field).
        el.contractUrl.addEventListener('click', () => {
            Brochure.log('contract url tap');
            el.urlfield.blur();
        });
        el.stop.addEventListener('click', () => {
            if (activeId === null) return;
            if (loading) Brochure.stop(activeId);
            else Brochure.reload(activeId);
        });
        el.overflow.addEventListener('click', toggleOverflowMenu);
        el.showTabs.addEventListener('click', toggleTabs);
        el.contractUrl.addEventListener('click', () => {
            const tab = activeTab();
            el.urlfield.value = tab ? displayUrl(tab.url) : '';
            el.urlfield.blur();
        });

        // ------------------------------------------------- address editing
        // Own state machine instead of the stock DOM juggling: enterEditing()
        // is idempotent, exitEditing() restores the displayed address, and
        // clearAddressField() empties the field without leaving the state.

        // exitEditing() can bounce focus between the chrome and page
        // WebViews; the resulting programmatic focus events must not re-enter
        // editing (that loop kept the bar in its editing layout with a stale
        // URL).  Only a real touch clears this.
        let suppressFocus = false;

        function enterEditing() {
            if (suppressFocus) {
                el.urlfield.blur();
                return;
            }
            if (urlEditing)
                return;
            Brochure.log('urlfield focus');
            expandBar();
            urlEditing = true;
            editGeneration++;
            document.body.classList.add('brochure-editing');
            // Hardware keys go to the focused Android view: keep them on the
            // chrome while editing (the page WebView otherwise holds focus).
            if (Brochure.setUrlFieldFocused)
                Brochure.setUrlFieldFocused(true);
            el.contractUrl.classList.remove('hidden');
            const tab = activeTab();
            if (!suppressAddressRefill && tab?.url && tab.url !== 'about:blank')
                el.urlfield.value = tab.url;
            updateClearButton();
            Brochure.showKeyboard(true);
            setTimeout(() => { el.urlfield.select(); }, 0);
        }

        function exitEditing() {
            if (!urlEditing)
                return;
            Brochure.log('urlfield exit editing');
            urlEditing = false;
            editGeneration++;
            document.body.classList.remove('brochure-editing');
            el.contractUrl.classList.add('hidden');
            el.stop.classList.add('clear-url-hidden');
            el.stop.classList.add('hidden');
            el.urlfield.classList.remove('urlRightPadding');
            hideSuggestions();
            const tab = activeTab();
            el.urlfield.value = tab ? displayUrl(tab.url) : '';
            el.urlfield.blur();
            suppressFocus = true;
            Brochure.showKeyboard(false);
            Brochure.setUrlFieldFocused(false);
        }

        // Android Back: unwind the chrome's own state.  Returns true when it
        // consumed the press; BrochureActivity then tries page history and
        // finally leaves the app.
        window.brochureBack = () => {
            if (el.contextMenu?.classList.contains('showFullContextMenu')) {
                hideContextMenu();
                return true;
            }
            if (currentDialogFinish) {
                currentDialogFinish(false);
                return true;
            }
            if (el.overflowMenu?.querySelector('.overflow-menu')) {
                toggleOverflowMenu();
                return true;
            }
            if (findOpen()) {
                closeFind();
                return true;
            }
            if (screenNode) {
                closeScreen();
                return true;
            }
            if (!el.tabsOverlay.classList.contains('hidden')) {
                hideTabs();
                return true;
            }
            if (urlEditing) {
                exitEditing();
                return true;
            }
            if (selecting) {
                exitSelection();
                return true;
            }
            return false;
        };

        function clearAddressField() {
            if (!urlEditing)
                return;
            Brochure.log('urlfield clear');
            suppressAddressRefill = true;
            el.urlfield.value = '';
            updateClearButton();
            el.urlfield.focus();
            suppressAddressRefill = false;
        }

        // The clear icon is shown only while there is text to clear.
        function updateClearButton() {
            if (!urlEditing)
                return;
            const hasText = el.urlfield.value.length > 0;
            el.stop.classList.toggle('clear-url-hidden', !hasText);
            el.stop.classList.toggle('hidden', !hasText);
            el.urlfield.classList.toggle('urlRightPadding', hasText);
        }

        // ---- search suggestions (stock: the address bar suggests as you
        // type; the fetch happens natively, see BrochureBridge).
        let suggestionTimer = null;
        let suggestionQuery = '';

        function positionSuggestions() {
            if (!el.actionBar)
                return;
            const height = Math.round(el.actionBar.getBoundingClientRect().height);
            el.suggestionList.style.bottom = `${height}px`;
        }

        function hideSuggestions() {
            clearTimeout(suggestionTimer);
            suggestionQuery = '';
            el.suggestionList.classList.add('hidden');
            el.suggestionList.innerHTML = '';
        }

        function renderSuggestions(items) {
            el.suggestionList.innerHTML = '';
            if (!items.length) {
                el.suggestionList.classList.add('hidden');
                return;
            }
            items.forEach(text => {
                const row = create('div', 'brochure-suggestion font-size-m', text);
                // Act on touchend, not click: with the soft keyboard open the
                // tap that dismisses it is consumed by the IME, so no click is
                // ever delivered.  mousedown's default is cancelled so the tap
                // does not blur the field in the first place.
                const choose = () => {
                    // Same path as pressing Enter: leave editing, show the
                    // text, let the bridge resolve URL versus search.
                    exitEditing();
                    el.urlfield.value = text;
                    Brochure.loadUrl(activeId, text);
                };
                // Cancelling the touch default at touchstart is what keeps
                // the tap alive: otherwise the IME dismissal cancels the
                // touch stream (no touchend, no click).
                row.addEventListener('touchstart', event => event.preventDefault());
                row.addEventListener('mousedown', event => event.preventDefault());
                row.addEventListener('touchend', event => {
                    event.preventDefault();
                    event.stopPropagation();
                    choose();
                });
                row.addEventListener('click', choose);
                el.suggestionList.appendChild(row);
            });
            positionSuggestions();
            el.suggestionList.classList.remove('hidden');
        }

        function onSuggestions(data) {
            // Ignore answers for text the field no longer holds.
            if (!urlEditing || data.query !== suggestionQuery
                    || data.query !== el.urlfield.value.replace(/^\s+|\s+$/g, ''))
                return;
            renderSuggestions(data.items || []);
        }

        function requestSuggestions() {
            const query = el.urlfield.value.replace(/^\s+|\s+$/g, '');
            if (!urlEditing || !query || !Brochure.fetchSuggestions) {
                hideSuggestions();
                return;
            }
            clearTimeout(suggestionTimer);
            suggestionTimer = setTimeout(() => {
                suggestionQuery = query;
                Brochure.fetchSuggestions(query);
            }, 200);
        }

        suggestionsHandler = onSuggestions;

        // Find in page: live search while typing, Enter jumps to the next hit.
        const findInput = el.findOnPage.querySelector('.find-input');
        let findTimer = null;
        findInput.addEventListener('input', () => {
            clearTimeout(findTimer);
            findTimer = setTimeout(() => {
                if (activeId !== null)
                    Brochure.findInPage(activeId, findInput.value);
            }, 150);
        });
        findInput.addEventListener('keydown', event => {
            if (event.keyCode === 13 && activeId !== null)
                Brochure.findNext(activeId, true);
        });
        el.urlfield.addEventListener('focus', enterEditing);
        el.urlfield.addEventListener('input', () => {
            updateClearButton();
            requestSuggestions();
        });
        el.urlfield.addEventListener('blur', () => {
            // Leaving the field is only honoured if nothing re-focuses it and
            // no editing action happened meanwhile (generation guard).
            const generation = editGeneration;
            // With the suggestion list open the blur may come from the very
            // tap on a suggestion (the IME dismissal blurs the field before
            // the row's click arrives).  Keep the rows alive long enough for
            // that click to navigate; it exits editing itself.
            const delay = el.suggestionList.classList.contains('hidden') ? 0 : 350;
            setTimeout(() => {
                if (!urlEditing || generation !== editGeneration)
                    return;
                if (document.activeElement === el.urlfield)
                    return;
                exitEditing();
            }, delay);
        });
        // Tap helper for the two address-bar icons.  Touches are handled on
        // touchend with the default prevented: this keeps focus on the URL
        // field and suppresses the synthesized click, so the action runs once.
        function bindTap(element, action) {
            element.addEventListener('touchstart', event => {
                event.preventDefault();
            });
            element.addEventListener('touchend', event => {
                event.preventDefault();
                event.stopPropagation();
                action();
            });
            element.addEventListener('click', event => {
                event.preventDefault();
                event.stopPropagation();
                action();
            });
        }

        // ---- gesture forwarding
        // After contracting the bar mid-gesture the page WebView is in front,
        // but Android keeps delivering the gesture to the chrome.  Replay it
        // into the page so one drag both minimizes the bar and scrolls.
        let forwardingGesture = false;
        let forwardStartX = 0, forwardStartY = 0, forwardMoved = false;

        function physicalX(touch) {
            return touch.clientX * (window.devicePixelRatio || 1);
        }

        function physicalY(touch) {
            return touch.clientY * (window.devicePixelRatio || 1);
        }

        function startForwarding(touch) {
            if (!Brochure.forwardTouch || !touch)
                return;
            forwardingGesture = true;
            forwardStartX = touch.clientX;
            forwardStartY = touch.clientY;
            forwardMoved = false;
            Brochure.forwardTouch(0, physicalX(touch), physicalY(touch));
        }

        document.addEventListener('touchmove', event => {
            if (!forwardingGesture)
                return;
            const touch = event.touches[0];
            if (!touch)
                return;
            event.preventDefault();
            if (Math.abs(touch.clientX - forwardStartX) + Math.abs(touch.clientY - forwardStartY) > 16)
                forwardMoved = true;
            Brochure.forwardTouch(2, physicalX(touch), physicalY(touch));
        }, { passive: false, capture: true });

        function endForwarding(event, cancelled) {
            if (!forwardingGesture)
                return;
            forwardingGesture = false;
            const touch = event.changedTouches[0];
            if (!touch)
                return;
            // A tap (no real movement) minimizes the bar and is cancelled so
            // the page does not activate whatever was under the finger.
            const action = cancelled || !forwardMoved ? 3 : 1;
            Brochure.forwardTouch(action, physicalX(touch), physicalY(touch));
            if (!cancelled && !forwardMoved)
                contractBar();
        }

        document.addEventListener('touchend', event => { endForwarding(event, false); }, true);
        document.addEventListener('touchcancel', event => { endForwarding(event, true); }, true);

        bindTap(el.contractUrl, () => {
            Brochure.log('contract url tap');
            exitEditing();
        });
        bindTap(el.stop, () => {
            if (urlEditing)
                clearAddressField();
            else if (activeId !== null)
                Brochure.stop(activeId);
        });

        el.urlfield.addEventListener('keydown', event => {
            Brochure.log(`urlfield key ${event.keyCode}`);
            if (event.keyCode === 13) {
                const value = el.urlfield.value.replace(/^\s+|\s+$/g, '');
                if (value && activeId !== null) {
                    // Leave editing synchronously.  Relying on the blur
                    // handler's async guard left the bar stuck in the editing
                    // layout (old URL, cancel button) whenever the field was
                    // re-focused while the new page loaded: syncTab skips the
                    // field and onPageFinished skips contractBar while
                    // urlEditing is true.
                    exitEditing();
                    // Show what was submitted until the page reports its URL
                    // (exitEditing restores the previous page's address).
                    el.urlfield.value = value;
                    Brochure.loadUrl(activeId, value);
                }
            }
        });
        // Hardware-keyboard shortcuts shown as hints in the tab menu:
        // K bookmarks, H history, W new tab.  Only while the menu is open and
        // never while a text field has focus.
        document.addEventListener('keydown', event => {
            if (el.tabsOverlay.classList.contains('hidden'))
                return;
            if (event.altKey || event.ctrlKey || event.metaKey)
                return;
            const target = event.target;
            const tag = target?.tagName ? target.tagName.toLowerCase() : '';
            if (tag === 'input' || tag === 'textarea' || (target?.isContentEditable))
                return;
            const key = event.key ? event.key.toLowerCase() : String.fromCharCode(event.keyCode || 0).toLowerCase();
            if (key === 'k')
                showBookmarks();
            else if (key === 'h')
                showHistory();
            else if (key === 'w')
                newTab(null);
        });

        document.addEventListener('touchstart', event => {
            suppressFocus = false;
            const overlayWasOpen = overlayDepth > 0;
            // The stock chrome closes the overflow menu when the uncovered
            // area is tapped (browser.js creates #overflow-close-area).
            const menu = el.overflowMenu.querySelector('.overflow-menu');
            if (menu && event.target !== el.overflow && !el.overflowMenu.contains(event.target)) {
                Brochure.log('overflow menu outside tap');
                toggleOverflowMenu();
            }
            const touch = event.changedTouches[0];
            if (touch)
                Brochure.log(`touch ${Math.round(touch.clientX)},${Math.round(touch.clientY)} target=${event.target.id || event.target.className || event.target.tagName}`);
            // Touching the page area contracts the bar (browser.js does the
            // same through its navigationbar.contract path).
            if (!touch)
                return;
            // The suggestion list floats above the bar but is chrome, not
            // page: touching it must not leave editing or contract the bar.
            if (el.suggestionList && el.suggestionList.contains(event.target))
                return;
            const barTop = el.actionBar.getBoundingClientRect().top;
            if (touch.clientY >= barTop) {
                // Touching the action bar moves Android focus to the chrome
                // WebView before the URL field gets DOM focus; doing it from
                // the field's focus handler blurred the field again.
                Brochure.setUrlFieldFocused(true);
            } else if (urlEditing) {
                // Touching or dragging the page leaves address editing and
                // minimizes the bar in the same gesture, so the next gesture
                // reaches the page.
                exitEditing();
                contractBar();
            } else if (!overlayWasOpen && !barContracted && !startMode) {
                // Forward the gesture; the bar slides with the scroll
                // direction reported by the page.  A plain tap still hides it.
                startForwarding(touch);
            }
        }, true);
        window.addEventListener('resize', layout);
        window.addEventListener('orientationchange', layout);
    }

    function cacheElements() {
        el.actionBar = $('action-bar-area');
        el.urlfield = $('urlfield');
        el.back = $('back');
        el.stop = $('stop');
        el.overflow = $('overflowmenu');
        el.overflowMenu = $('OverflowMenu');
        el.navBar = $('navigationbar');
        el.showTabs = $('showtabscontainer');
        el.tabCounter = $('tabCounter');
        el.title = $('TitleBar_Title');
        el.infoBar = $('infobartender');
        el.contextMenu = $('contextMenu');
        el.dialog = $('dialog');
        el.dialogPanel = $('dialog-panel');
        el.findOnPage = $('find_on_page');
        el.contractUrl = $('contracturl');
        el.locationbar = $('locationbar');
        el.miniBar = $('mini-bar');
        el.miniBarUrl = $('mini-bar-url');
        el.miniBarCert = $('mini-bar-cert');
        el.urlfield.setAttribute('placeholder', 'Enter address or search term');
        el.miniBar.addEventListener('click', () => {
            Brochure.log('mini bar tap');
            expandBar();
        });

        // The stock loading gauge (#load-progress-bar) sits outside the action
        // bar, at the top edge of whichever bar is visible - the full bar, or
        // the mini bar once the bar is contracted (mini-bar-visible).  Ours is
        // positioned at runtime from the measured bar heights.
        el.progress = create('div');
        el.progress.id = 'brochure-progress';
        el.progress.style.height = `${designUnit * 0.5}px`;
        document.body.appendChild(el.progress);

        // Start page shown for an empty tab.  The page WebView is hidden in
        // this state so this is the real content.
        el.start = create('div', 'brochure-start hidden');
        const startScroll = create('div', 'brochure-start-scroll');
        el.startGrid = create('div', 'brochure-start-grid grid-container');
        startScroll.appendChild(el.startGrid);
        el.start.appendChild(startScroll);
        el.selectBar = create('div', 'brochure-select-bar hidden');
        el.start.insertBefore(el.selectBar, startScroll);
        document.body.appendChild(el.start);

        // Tab switcher panel, rebuilt from the stock tabbar's design.  The
        // panel slides in from the left; the strip on its right closes it and
        // the action bar below stays usable, as on BB10.
        el.suggestionList = create('div', 'brochure-suggestions hidden');
        document.body.appendChild(el.suggestionList);
        el.tabsOverlay = create('div', 'brochure-tabs hidden');
        el.tabsPanel = create('div', 'brochure-tabs-panel');
        el.tabsScroll = create('div', 'brochure-tabs-scroll');
        el.tabsPanel.appendChild(el.tabsScroll);
        el.tabsClose = create('div', 'brochure-tab-close');
        el.tabsClose.addEventListener('click', hideTabs);
        el.tabsOverlay.appendChild(el.tabsPanel);
        el.tabsOverlay.appendChild(el.tabsClose);
        document.body.appendChild(el.tabsOverlay);

        const style = document.createElement('style');
        style.textContent = `
            :root {
                --brochure-tab-width: 592px;
                --brochure-tab-ratio: 82.2%;
                --brochure-text: #f0f0f0;
                --brochure-bar-bg: #282828;
                --brochure-panel-bg: #1E1E1E;
                --brochure-accent: #0092CC;
                --brochure-dim: #b1b1b1;
                --brochure-hairline: rgba(255, 255, 255, .1);
            }
            #action-bar-area {
                position: relative;
                z-index: 1;
                transition: transform .3s ease-out;
            }
            body.brochure-bar-contracted #action-bar-area { transform: translateY(100%); }
            #mini-bar {
                z-index: 0;
                visibility: hidden;
                background: var(--brochure-bar-bg);
                color: var(--brochure-text);
                font-size: 25px;
                align-items: center;
                padding: 0 16px;
                box-sizing: border-box;
            }
            body.brochure-bar-contracted #mini-bar { visibility: visible; }
            #mini-bar-cert {
                background-position: center;
                background-repeat: no-repeat;
                background-size: 100%;
            }
            #mini-bar-url {
                overflow: hidden;
                white-space: nowrap;
                text-overflow: ellipsis;
            }

            .brochure-tabs { position: fixed; inset: 0; z-index: 9999; display: flex; }
            .brochure-tabs.hidden { display: none; }
            .brochure-tabs-panel {
                width: var(--brochure-tab-ratio);
                max-width: 100%;
                background: var(--brochure-panel-bg);
                color: var(--brochure-text);
                display: flex;
                flex-direction: column;
                box-shadow: inset -12px 0 25px -7px rgba(0, 0, 0, .6);
                transform: translateX(-100%);
                transition: transform .3s ease-out;
            }
            .brochure-tabs.show .brochure-tabs-panel { transform: translateX(0); }
            .brochure-tab-close { flex: 1; }
            #navigationbar { transition: transform .3s ease-out; }
            #navigationbar.brochure-tab-menu {
                transform: translateX(var(--brochure-tab-width));
            }
            #navigationbar.brochure-tab-menu #showtabscontainer { position: relative; z-index: 3; }
            #navigationbar.brochure-tab-menu #overflowmenu { display: none !important; }

            .brochure-tabs-scroll { flex: 1; overflow-y: auto; display: flex; flex-direction: column; }
            .brochure-tb-spacer { flex: 1 1 auto; min-height: 0; }
            .brochure-tb-list { display: flex; flex-direction: column; min-height: 100%; }
            .brochure-tb-row {
                display: flex;
                align-items: center;
                min-height: 96px;
                position: relative;
                border-top: 2px solid #414141;
                background: var(--brochure-panel-bg);
            }
            .brochure-tb-row:first-child { border-top: 0; }
            .brochure-tb-icon {
                width: 72px;
                height: 72px;
                margin: 0 20px;
                background-size: contain;
                background-repeat: no-repeat;
                background-position: center;
                flex: none;
            }
            .brochure-tb-text {
                flex: 1;
                min-width: 0;
                overflow: hidden;
                white-space: nowrap;
                text-overflow: ellipsis;
                font-size: 32px;
            }
            .brochure-tb-shortcut {
                padding: 0 24px;
                color: var(--brochure-dim);
                font-size: 26px;
                text-transform: uppercase;
                flex: none;
            }
            .brochure-tb-tab-image {
                width: 108px;
                height: 108px;
                margin-right: 12px;
                flex: none;
                background: url('extensions/tabbar/assets/av_default_tab_list_dk.png') center/cover;
            }
            .brochure-tb-tab-text {
                flex: 1;
                min-width: 0;
                display: flex;
                flex-direction: column;
                justify-content: center;
                overflow: hidden;
            }
            .brochure-tb-title {
                font-size: 32px;
                overflow: hidden;
                white-space: nowrap;
                text-overflow: ellipsis;
            }
            .brochure-tb-url {
                font-size: 22px;
                color: #909090;
                overflow: hidden;
                white-space: nowrap;
                text-overflow: ellipsis;
                direction: ltr;
            }
            .brochure-tb-selected { background: var(--brochure-accent); }
            .brochure-tb-selected .brochure-tb-url { color: #fafafa; }
            .brochure-tb-close {
                align-self: stretch;
                width: 80px;
                flex: none;
                background: url('assets/cs_close.png') center/24px no-repeat;
            }

            .brochure-start {
                position: fixed;
                inset: 0 0 80px;
                background: #000;
                color: var(--brochure-text);
                z-index: 1;
                display: flex;
                flex-direction: column;
                transition: transform .3s ease-out;
            }
            .brochure-start.hidden { display: none; }
            .brochure-start-scroll { flex: 1; overflow-y: auto; padding: 16px 0; }
            .brochure-start-grid { display: flex; flex-wrap: wrap; }
            .brochure-start-grid .gridItemGeneric { margin-bottom: 8px; }
            .brochure-select-bar {
                display: flex;
                align-items: center;
                padding: 0 .8em;
                min-height: 2.4em;
                background: var(--brochure-bar-bg);
                border-bottom: 2px solid var(--brochure-hairline);
            }
            .brochure-select-bar.hidden { display: none; }
            .brochure-select-title {
                flex: 1;
                min-width: 0;
                overflow: hidden;
                white-space: nowrap;
                text-overflow: ellipsis;
                color: var(--brochure-text);
            }
            .brochure-select-action { padding: 0 .5em; color: var(--brochure-accent); }
            .brochure-select-action.disabled { color: rgba(240, 240, 240, .3); }

            .brochure-screen {
                position: fixed;
                inset: 0;
                background: var(--brochure-bar-bg);
                color: var(--brochure-text);
                z-index: 10;
                display: flex;
                flex-direction: column;
            }
            .brochure-screen-head {
                display: flex;
                align-items: center;
                height: 80px;
                background: var(--brochure-bar-bg);
                border-bottom: 2px solid var(--brochure-hairline);
                flex: none;
                position: relative;
            }
            .brochure-screen-back {
                display: flex;
                align-items: center;
                padding: 0 16px;
                min-width: 80px;
                position: relative;
                z-index: 1;
            }
            .brochure-screen-back-icon { width: 40px; height: 40px; }
            /* The title is centred over the whole header, not over the space
               left between the back button and the actions (they differ in width). */
            .brochure-screen-title {
                position: absolute;
                left: 0;
                right: 0;
                text-align: center;
                overflow: hidden;
                white-space: nowrap;
                text-overflow: -blackberry-fade;
                pointer-events: none;
            }
            .brochure-screen-action {
                min-width: 160px;
                margin-left: auto;
                text-align: right;
                padding-right: 24px;
                color: var(--brochure-accent);
                position: relative;
                z-index: 1;
            }
            .brochure-screen-list { flex: 1; overflow-y: auto; background: #000; }
            .brochure-screen-list .listItemGeneric { background: var(--brochure-bar-bg); }
            .brochure-screen-list .listItemTextDiv { min-width: 0; }
            .brochure-screen-list .list-item-title,
            .brochure-screen-list .list-item-description {
                white-space: nowrap;
                overflow: hidden;
                text-overflow: ellipsis;
            }
            .brochure-group-head {
                height: 40px;
                line-height: 40px;
                padding: 0 16px;
                color: #828282;
                border-bottom: 2px solid rgba(255, 255, 255, .25);
                background: var(--brochure-bar-bg);
            }

            .brochure-bm-search {
                padding: 12px 20px;
                background: var(--brochure-bar-bg);
                border-bottom: 2px solid var(--brochure-hairline);
            }
            .brochure-bm-search input { width: 100%; box-sizing: border-box; }
            .brochure-bm-form { padding: 24px 20px; }
            .brochure-bm-field { margin-bottom: 24px; }
            .brochure-bm-label { color: var(--brochure-dim); margin-bottom: 10px; }
            .brochure-bm-field input { width: 100%; box-sizing: border-box; }
            .brochure-bm-error { color: #FF6B6B; margin-top: 6px; }
            .brochure-bm-hint { color: var(--brochure-dim); }
            .brochure-empty { padding: 64px 32px; text-align: center; color: #7D7D7D; }
            .brochure-row-action {
                position: absolute;
                right: 0;
                top: 0;
                height: 100%;
                display: flex;
                align-items: center;
                padding: 0 24px;
                color: var(--brochure-accent);
                z-index: 2;
            }
            .brochure-row-has-action { padding-right: 150px; box-sizing: border-box; }

            #brochure-progress {
                position: fixed;
                left: 0;
                right: 0;
                bottom: 80px;
                height: 4px;
                width: 0;
                background: var(--brochure-accent);
                opacity: 0;
                z-index: 20;
                transition: opacity .25s linear, width .2s linear;
            }
            #brochure-progress.active { opacity: 1; }

            .brochure-suggestions {
                position: fixed;
                left: 0;
                right: 0;
                background: var(--brochure-bar-bg);
                z-index: 30;
                display: flex;
                flex-direction: column;
                border-top: 2px solid var(--brochure-hairline);
                max-height: calc(100% - 80px);
                overflow-y: auto;
            }
            .brochure-suggestions.hidden { display: none; }
            .brochure-suggestion {
                padding: 0 24px;
                min-height: 88px;
                display: flex;
                align-items: center;
                color: var(--brochure-text);
                border-bottom: 2px solid var(--brochure-hairline);
                overflow: hidden;
                white-space: nowrap;
                text-overflow: ellipsis;
            }
            .brochure-suggestion:last-child { border-bottom: 0; }
            .brochure-suggestion:active { background: var(--brochure-accent); }

            .find-status { margin-left: 16px; color: var(--brochure-dim); align-self: center; }

            body.brochure-editing :is(#showtabscontainer, #back, #overflowmenu) {
                width: 0 !important;
                opacity: 0 !important;
                pointer-events: none;
            }
            body.brochure-editing #contracturl { display: block; min-height: 100% !important; }
            body.brochure-editing #urlfield { height: 64px; min-height: 64px; max-height: 64px; }
            .brochure-editing #locationbar { position: relative; margin-left: 2.5%; } /* field inset, ratio of screen width */
            #urlfield { font-size: 30px; }

            /* The clear icon is the stock circle-x, one asset per device class
               (the same files the stock search-cancel rule uses). */
            @media only screen and (width:720px) {
                body.brochure-editing #stop {
                    background-image: url(assets/dark/design-units-8/core_textinput_icon_delete_d.png);
                }
            }
            @media only screen and (width:768px) {
                body.brochure-editing #stop {
                    background-image: url(assets/dark/design-units-10/core_textinput_icon_delete_d.png);
                }
            }
            @media only screen and (width:1080px), only screen and (width:1440px) {
                body.brochure-editing #stop {
                    background-image: url(assets/dark/design-units-12/core_textinput_icon_delete_d.png);
                }
            }
            body.brochure-page-active :is(#tab, #page) { background: transparent !important; }
            body.brochure-page-active #screen-area { background: transparent !important; }
        `;
        document.head.appendChild(style);
    }

    // BB10's chrome sets the document base font from the system font size
    // (iris/startup -> document.body.style.fontSize, clamped to 30..54px).
    // Every stock font-size class is relative to it (font-size-m = 1em).
    // Android has no BB10 system font size, so use the same design-unit
    // scale as the stock CSS: 30px at design-unit 8 (the clamp minimum,
    // which matches the phone capture) = 3.75 du.
    let designUnit = 8;

    function applySystemFontSize() {
        const link = document.querySelector('link[href*="design-unit"]');
        const match = link && /design-unit-(\d+)/.exec(link.getAttribute('href'));
        if (match)
            designUnit = parseInt(match[1], 10);
        document.body.style.fontSize = `${3.75 * designUnit}px`;
    }

    function start() {
        cacheElements();
        applySystemFontSize();
        bind();
        // The stock chrome removes this when the first page is ready; the page
        // WebView is what shows behind the chrome.
        $('screen-area').classList.remove('background');
        $('page').style.background = 'transparent';
        document.documentElement.style.background = 'transparent';
        document.body.style.background = 'transparent';
        el.stop.classList.add('hidden');
        layout();
        refreshStartPage();
        // A home-screen shortcut can hand us a URL at launch.
        newTab(Brochure.takePendingUrl ? (Brochure.takePendingUrl() || null) : null);
        setTimeout(diagnose, 1500);
    }

    // Warm entry point for home-screen shortcuts (BrochureActivity.onNewIntent).
    window.brochureOpenUrl = url => {
        if (!url)
            return;
        if (activeId !== null)
            Brochure.loadUrl(activeId, url);
        else
            newTab(url);
    };

    function diagnose() {
        function rect(id) {
            const node = $(id);
            if (!node) return `${id}:missing`;
            const r = node.getBoundingClientRect();
            const c = window.getComputedStyle(node);
            return `${id}:${JSON.stringify({ x: Math.round(r.x), y: Math.round(r.y),
    w: Math.round(r.width), h: Math.round(r.height), display: c.display,
    visibility: c.visibility, opacity: c.opacity, transform: c.transform,
    zIndex: c.zIndex })}`;
        }
        function bg(id) { const n = $(id); return n ? window.getComputedStyle(n).backgroundColor : 'missing'; }
        Brochure.log(`DIAG tabbg=${bg('tab')} pagebg=${bg('page')} bodybg=${bg('body')} active=${document.activeElement.id}`);
        Brochure.log(`DIAG inner=${window.innerWidth}x${window.innerHeight} ${rect('action-bar-area')} ${rect('urlfield')} ${rect('screen-area')} ${rect('tab')}`);
        Brochure.log(`DIAG edit ${rect('locationbar')} ${rect('stop')} ${rect('contracturl')} ${rect('rightmostaction_container')}`);
    }

    if (document.readyState === 'loading')
        document.addEventListener('DOMContentLoaded', start);
    else
        start();
})();
