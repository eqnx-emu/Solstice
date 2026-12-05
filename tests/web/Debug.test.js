import { mount, flushPromises } from '@vue/test-utils'
import { afterEach, describe, expect, it, vi } from 'vitest'

vi.mock('../../src_assets/common/assets/web/Navbar.vue', () => ({
  default: { template: '<div />' },
}))

import Debug from '../../src_assets/common/assets/web/Debug.vue'

const session = {
  lines: [
    { t: 1000, k: 'h', client: 'Switch', solstice: '2026.1204.0' },
    { t: 1000, k: 'info', equinox: '1.17.0', video: { w: 1280, h: 720 } },
    { t: 2000, k: 's', shown_fps: 60, total_ms: 40, cpu: [20, 40] },
    { t: 3000, k: 's', shown_fps: 30, total_ms: 90, cpu: [30, 50] },
    { t: 3100, k: 'h', enc_ms: 3 },
    { t: 3200, k: 'e', ev: 'mark', msg: 'stutter' },
    { t: 3300, k: 'e', ev: 'save_state' },
  ],
  summary: {
    marks: 1,
    net_lost: 0,
    worst: [{ field: 'total_ms', t: 3000, value: 90, changes: [{ field: 'docked', from: false, to: true }, { event: 'mark', msg: 'stutter', t: 3200 }] }],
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
      return { ok: true, json: async () => ({ sessions: [{ id: '20261205-110000-a1b2', client: 'Switch', start: 1000, end: 62000, size: 2048 }] }) }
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
      mocks: { $t: key => key, $route: { query }, $router: { push } },
      provide: { i18n: { t: key => key } },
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
    expect(wrapper.text()).toContain('2 KB')
  })

  it('shows the charts, worst moments and every event of a session', async () => {
    const { wrapper } = await mountDebug({ session: '20261205-110000-a1b2' })
    expect(wrapper.findAll('figure').map(figure => figure.find('b').text())).toEqual(['debug.chart_fps', 'debug.chart_latency', 'debug.chart_console', 'debug.chart_host'])
    expect(wrapper.findAll('.debug-mark')).toHaveLength(4)
    expect(wrapper.text()).toContain('docked: false → true')
    expect(wrapper.text()).toContain('save_state')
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
})
