import { flushPromises, mount } from '@vue/test-utils'
import { afterEach, beforeEach, expect, it, vi } from 'vitest'

vi.mock('../../src_assets/common/assets/web/Navbar.vue', () => ({
  default: { template: '<div />' },
}))

import Config from '../../src_assets/common/assets/web/Config.vue'

let respond

beforeEach(() => {
  Element.prototype.scrollIntoView = vi.fn()
  vi.stubGlobal('fetch', vi.fn((_url, options) => options
    ? new Promise((resolve, reject) => { respond = { resolve, reject } })
    : Promise.resolve({ json: async () => ({ platform: 'windows', status: true, version: '1' }) })))
})

afterEach(() => vi.unstubAllGlobals())

/**
 * @brief Mount the settings with one change and press Save.
 *
 * @return {Promise<import('@vue/test-utils').VueWrapper>} Mounted settings that wait for the server.
 */
async function saveChange() {
  const wrapper = mount(Config, {
    global: {
      mocks: { $t: (key, params) => [key, ...Object.values(params || {})].join(' ') },
      provide: { i18n: { t: key => key } },
      stubs: { ContainerEncoders: true, General: true },
    },
  })
  await flushPromises()
  expect(wrapper.find('footer').exists()).toBe(false)
  wrapper.vm.config.port = '48000'
  await wrapper.vm.$nextTick()
  await wrapper.get('footer .btn').trigger('click')
  return wrapper
}

it('locks the buttons while it saves', async () => {
  const wrapper = await saveChange()
  expect(wrapper.get('footer').text()).toContain('config.saving')
  expect(wrapper.findAll('footer .btn').every(button => button.element.disabled)).toBe(true)

  respond.resolve({ status: 200 })
  await flushPromises()
  expect(wrapper.get('footer').text()).toContain('config.saved_not_applied')
})

it('keeps a change made while it saves', async () => {
  const wrapper = await saveChange()
  wrapper.vm.config.port = '49000'
  respond.resolve({ status: 200 })
  await flushPromises()
  expect(wrapper.get('footer').text()).toContain('config.unsaved_changes')
})

it('shows why the server refused and opens the option it names', async () => {
  const wrapper = await saveChange()
  const response = { status: 400, json: async () => ({ error: "'port' is out of range" }) }
  respond.resolve({ ...response, clone: () => response })
  await flushPromises()
  expect(wrapper.get('footer').text()).toContain("config.save_failed 'port' is out of range")

  await wrapper.get('footer .btn-link').trigger('click')
  expect(wrapper.vm.currentTab).toBe('network')
})

it('reports a server that does not answer', async () => {
  const wrapper = await saveChange()
  respond.reject(new Error('Failed to fetch'))
  await flushPromises()
  expect(wrapper.get('footer').text()).toContain('config.save_failed Failed to fetch')
  expect(wrapper.get('footer .btn').element.disabled).toBe(false)
})

it('finds options by name and by help, not by translation key', async () => {
  const texts = { 'config.port': 'Porta', 'config.upnp': 'UPnP', 'config.upnp_desc': 'Abre a PORTA no roteador', 'config.locale': 'Idioma' }
  const wrapper = mount(Config, {
    global: { mocks: { $t: key => texts[key] ?? key }, provide: { i18n: { t: key => key } }, stubs: { ContainerEncoders: true, General: true } },
  })
  await flushPromises()
  const find = text => { wrapper.vm.searchQuery = text; return wrapper.vm.searchResults.map(option => option.key) }
  expect(find('pórta')).toEqual(['port', 'upnp'])
  expect(find('desc')).toEqual([])
})
