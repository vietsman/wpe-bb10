// Downloads screen: list of downloads reported by the engine.
//
// The engine emits download events through its control API; until that is
// wired this screen renders the empty state.

import { screenHeader, emptyState } from './shared.js';

export function render() {
    const section = document.createElement('section');
    section.className = 'screen-body bb-light';
    section.append(screenHeader('Downloads'));
    section.append(emptyState('No downloads.'));
    return section;
}
