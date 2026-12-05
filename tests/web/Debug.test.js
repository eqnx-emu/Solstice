import { mount, flushPromises } from '@vue/test-utils'
import { afterEach, describe, expect, it, vi } from 'vitest'

vi.mock('../../src_assets/common/assets/web/Navbar.vue', () => ({
  default: { template: '<div />' },
}))

import Debug from '../../src_assets/common/assets/web/Debug.vue'
import en from '../../src_assets/common/assets/web/public/assets/locale/en.json'
import ptBR from '../../src_assets/common/assets/web/public/assets/locale/pt_BR.json'
import source from '../../src_assets/common/assets/web/Debug.vue?raw'
import cpp from '../../src/debug_sessions.cpp?raw'

const session = {
  lines: [
    { t: 1000, k: 'h', client: 'Switch', solstice: '2026.1204.0' },
    { t: 1000, k: 'info', equinox: '1.17.0', video: { w: 1280, h: 720, fps: 60, decoder: 'hw', queue: 3, handheld: true } },
    { t: 2000, k: 's', shown_fps: 60, total_ms: 40, cpu: [20, 40] },
    { t: 3000, k: 's', shown_fps: 30, total_ms: 90, cpu: [30, 50] },
    { t: 3100, k: 'h', enc_ms: 3 },
    { t: 3200, k: 'e', ev: 'mark', msg: 'stutter' },
    { t: 3300, k: 'e', ev: 'save_state' },
    { t: 3400, k: 'e', ev: 'new_event', msg: 'kept' },
  ],
  summary: {
    marks: 1,
    net_lost: 0,
    unclosed: true,
    worst: [
      { field: 'total_ms', t: 3000, value: 90, gap_ms: 120, changes: [{ field: 'docked', from: false, to: true }, { event: 'mark', msg: 'stutter', t: 3200 }] },
      { field: 'gap_ms', t: 3000, value: 120, gap_ms: 120, changes: [] },
    ],
  },
}

/**
 * @brief Mount the debug page with mocked API responses.
 *
 * @param {object} query Route query.
 * @return {Promise<object>} Mounted wrapper and the fetch mock.
 */
async function mountDebug(query) {
  const fetch = vi.fn(async (url, options) => {
    if (url === './api/debug/sessions') {
      return { ok: true, json: async () => ({ sessions: [{ id: '20261205-110000-a1b2', client: 'Switch', start: 1000, end: 62000, size: 2048, unclosed: true }, { id: 'closed', start: 0, end: null, size: 10, unclosed: false }] }) }
    }
    if (url === './api/debug/sessions/20261205-110000-a1b2') {
      return { ok: true, status: 200, json: async () => (options?.method === 'DELETE' ? { status: true } : session) }
    }
    throw new Error(`Unexpected fetch: ${url}`)
  })
  vi.stubGlobal('fetch', fetch)
  const push = vi.fn()
  const wrapper = mount(Debug, {
    global: {
      mocks: { $t: (key, values) => (values ? `${key} ${JSON.stringify(values)}` : key), $route: { query }, $router: { push } },
      provide: { i18n: { t: (key, values) => (values ? `${key} ${JSON.stringify(values)}` : key) } },
      stubs: { RouterLink: { template: '<a><slot /></a>' } },
    },
  })
  await flushPromises()
  return { wrapper, fetch, push }
}

afterEach(() => {
  vi.unstubAllGlobals()
})

describe('debug page', () => {
  it('lists the sessions', async () => {
    const { wrapper } = await mountDebug({})
    expect(wrapper.text()).toContain('20261205-110000-a1b2')
    expect(wrapper.text()).toContain('Switch')
    expect(wrapper.text()).toContain('1:01')
    expect(wrapper.text()).toContain('debug.size_kb {"size":2}')
    expect(wrapper.findAll('.sx-tag').map(tag => tag.text())).toEqual(['debug.unclosed'])
    expect(wrapper.findAll('tbody th a').map(link => link.text())).toEqual([new Date(1000).toLocaleString(), '-'])
  })

  it('shows the charts, worst moments and every event of a session', async () => {
    const { wrapper } = await mountDebug({ session: '20261205-110000-a1b2' })
    expect(wrapper.findAll('figure').map(figure => figure.find('b').text())).toEqual(['debug.chart_fps', 'debug.chart_latency', 'debug.chart_console', 'debug.chart_host'])
    expect(wrapper.findAll('.debug-mark')).toHaveLength(4)
    expect(wrapper.text()).toContain('debug.field_docked: debug.no → debug.yes')
    expect(wrapper.text()).toContain('debug.event debug.ev_mark: stutter')
    expect(wrapper.findAll('.debug-events b').map(b => b.text())).toEqual(['debug.ev_mark', 'debug.ev_save_state', 'new_event'])
    expect(wrapper.find('.sx-bad').text()).toContain('debug.unclosed')
    expect(wrapper.findAll('.debug-worst > li').map(li => li.text().includes('debug.gap {"ms":120}'))).toEqual([true, false])
    expect(wrapper.text()).toContain('debug.video_size {"w":1280,"h":720}, debug.video_fps {"fps":60}, debug.decoder_hw, debug.queue {"frames":3}, debug.ev_handheld')
    expect(wrapper.text()).toContain('debug.field_shown_fps')
    expect(wrapper.text()).toContain('2026.1204.0')
    expect(wrapper.find('a[download]').attributes('href')).toBe('./api/debug/sessions/20261205-110000-a1b2/download')

    await wrapper.find('.debug-worst button').trigger('click')
    expect(wrapper.find('.debug-cursor').exists()).toBe(true)
  })

  it('deletes a session after asking', async () => {
    vi.stubGlobal('confirm', () => true)
    const { wrapper, fetch, push } = await mountDebug({ session: '20261205-110000-a1b2' })
    await wrapper.find('.btn-sx-danger').trigger('click')
    await flushPromises()
    expect(fetch).toHaveBeenLastCalledWith('./api/debug/sessions/20261205-110000-a1b2', { method: 'DELETE' })
    expect(push).toHaveBeenCalledWith({ query: {} })
  })

  it('has every key it uses in English and Brazilian Portuguese', () => {
    const strings = text => [...text.matchAll(/'([a-z_]+)'|"([a-z_]+)"/g)].map(match => match[1] || match[2])
    const suffixes = {
      chart_: [...source.matchAll(/^\s*\['([a-z]+)', \[\[/gm)].map(match => match[1]),
      decoder_: strings(source.match(/\[([^\]]*)\]\.includes\(v\.decoder\)/)[1]),
      ev_: strings(source.match(/const EVENTS = \[([^\]]+)\]/)[1]),
      field_: [
        ...[...source.matchAll(/\['[shr]', '([a-z_]+)'\]/g)].map(match => match[1]),
        ...[...cpp.matchAll(/add_changes\([^{]*\{([^}]*)\}/g)].flatMap(match => strings(match[1])),
      ],
      worst_: [...cpp.matchAll(/pick_worst\(worst, "([a-z_]+)"/g)].map(match => match[1]),
    }
    const used = [...new Set([...source.matchAll(/debug\.([a-z_]+)/g)].map(match => match[1]))]
    const keys = used.flatMap(key => {
      if (!key.endsWith('_')) {
        return [key]
      }
      expect(suffixes[key], `suffixes of debug.${key}`).toBeDefined()
      expect(suffixes[key].length).toBeGreaterThan(1)
      return suffixes[key].map(suffix => key + suffix)
    })
    expect(keys.length).toBeGreaterThan(100)
    for (const key of keys) {
      expect(en.debug, key).toHaveProperty(key)
    }
    expect(Object.keys(ptBR.debug).sort()).toEqual(Object.keys(en.debug).sort())
    expect(ptBR.navbar.debug).toBeTruthy()
  })
})
