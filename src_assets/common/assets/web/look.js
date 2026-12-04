/**
 * @brief Tell the stylesheet which page is open.
 *
 * @param {string} path Route path.
 */
export function paint(path) {
  document.documentElement.dataset.room = path.split('/')[1] || 'home'
}

/**
 * @brief Move the name on the wall, so that a change of page or category is visible.
 *
 * @param {number} place Place of the page or category in its menu.
 */
export function slide(place) {
  // The page must be drawn in its earlier place first, or nothing moves.
  requestAnimationFrame(() => requestAnimationFrame(() => {
    document.documentElement.style.setProperty('--shift', `${place * -16}px`)
  }))
}
