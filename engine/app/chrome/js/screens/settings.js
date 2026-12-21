// Phase 3 screen placeholder: proves the lazy import path.
export function render(name) {
    const section = document.createElement('section');
    section.className = 'screen bb-light';
    const header = document.createElement('header');
    header.className = 'screen-header';
    header.textContent = name.charAt(0).toUpperCase() + name.slice(1);
    section.append(header);
    const body = document.createElement('p');
    body.className = 'screen-body';
    body.textContent = 'Coming in Phase 3.';
    section.append(body);
    return section;
}
