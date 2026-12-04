import { mount } from '@vue/test-utils'
import { beforeEach, expect, it, vi } from 'vitest'

import ThemeToggle from '../../src_assets/common/assets/web/ThemeToggle.vue'
import { loadAutoTheme } from '../../src_assets/common/assets/web/theme'

let systemTheme

beforeEach(() => {
  localStorage.clear()
  systemTheme = { matches: true, addEventListener: vi.fn() }
  vi.stubGlobal('matchMedia', () => systemTheme)
})

it('keeps the chosen theme after a reload', async () => {
  loadAutoTheme()
  expect(document.documentElement.dataset.theme).toBe('pc')

  const options = { global: { mocks: { $t: key => key } } }
  await mount(ThemeToggle, options).get('select').setValue('nord')
  delete document.documentElement.dataset.theme
  loadAutoTheme()
  expect(document.documentElement.dataset.theme).toBe('nord')
  expect(mount(ThemeToggle, options).get('select').element.value).toBe('nord')

  await mount(ThemeToggle, options).get('select').setValue('random')
  expect(document.documentElement.dataset.theme).not.toBe('nord')
  expect(localStorage.getItem('theme')).toBe(document.documentElement.dataset.theme)
})

it('follows the system when the theme is automatic', () => {
  localStorage.setItem('theme', 'auto')
  loadAutoTheme()
  expect(document.documentElement.dataset.theme).toBe('paper')
  systemTheme.matches = false
  systemTheme.addEventListener.mock.calls[0][1]()
  expect(document.documentElement.dataset.theme).toBe('pc')
})
