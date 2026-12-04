export const themes = {
    equinox: ['pc', 'paper', 'rooms'],
    dark: ['dark', 'dracula', 'mocha', 'ember', 'rose-pine', 'moonlight', 'slate', 'midnight', 'nord'],
    light: ['light', 'alucard', 'latte', 'ember-light', 'rose-pine-dawn', 'sunshine', 'indigo', 'ocean', 'forest', 'rose', 'lavender', 'monochrome'],
}

export const getPreferredTheme = () => localStorage.getItem('theme') || 'pc'

const setTheme = theme => {
    const systemTheme = window.matchMedia('(prefers-color-scheme: light)').matches ? 'paper' : 'pc'
    document.documentElement.dataset.theme = theme === 'auto' ? systemTheme : theme
}

export const setStoredTheme = theme => {
    localStorage.setItem('theme', theme)
    setTheme(theme)
}

export const pickRandomTheme = () => {
    const values = Object.values(themes).flat().filter(value => value !== getPreferredTheme())
    return values[Math.floor(Math.random() * values.length)]  // NOSONAR(javascript:S2245) random not used for cryptography here
}

export function loadAutoTheme() {
    setTheme(getPreferredTheme())
    window.matchMedia('(prefers-color-scheme: light)').addEventListener('change', () => setTheme(getPreferredTheme()))
}
