<template>
  <Navbar></Navbar>
  <main id="content" class="container sx-page">
    <header class="sx-page-header">
      <div>
        <h1>{{ $t('debug.title') }}</h1>
        <p class="sx-hint">{{ $t('debug.page_desc') }}</p>
      </div>
    </header>

    <div v-if="error" class="alert alert-danger" role="alert">{{ error }}</div>

    <section v-if="!id" class="sx-panel">
      <div class="sx-panel-head"><h2>{{ $t('debug.sessions') }}</h2></div>
      <div class="sx-panel-body">
        <p v-if="!sessions.length" class="sx-hint">{{ $t('debug.no_sessions') }}</p>
        <div v-else class="table-responsive">
          <table class="table align-middle mb-0">
            <thead>
              <tr>
                <th scope="col">{{ $t('debug.date') }}</th>
                <th scope="col">{{ $t('debug.client') }}</th>
                <th scope="col">{{ $t('debug.duration') }}</th>
                <th scope="col">{{ $t('debug.size') }}</th>
              </tr>
            </thead>
            <tbody>
              <tr v-for="session in sessions" :key="session.id">
                <th scope="row">
                  <RouterLink :to="{ query: { session: session.id } }">{{ date(session.start) }}</RouterLink>
                  <span class="d-block sx-mono sx-hint">{{ session.id }}</span>
                  <span v-if="session.unclosed" class="d-block sx-tag sx-bad" :title="$t('debug.unclosed_desc')">{{ $t('debug.unclosed') }}</span>
                </th>
                <td>{{ session.client || '-' }}</td>
                <td>{{ duration(session.start, session.end) }}</td>
                <td>{{ size(session.size) }}</td>
              </tr>
            </tbody>
          </table>
        </div>
      </div>
    </section>

    <template v-else-if="session">
      <section class="sx-panel">
        <div class="sx-panel-head">
          <div>
            <h2>{{ date(start) }}</h2>
            <p class="sx-mono sx-hint">{{ id }}</p>
          </div>
          <div class="d-flex gap-2 flex-wrap">
            <RouterLink class="btn btn-outline-secondary" :to="{ query: {} }">{{ $t('debug.back') }}</RouterLink>
            <a class="btn btn-accent" :href="`./api/debug/sessions/${encodeURIComponent(id)}/download`" :download="`${id}.jsonl`">{{ $t('debug.export') }}</a>
            <button class="btn btn-sx-danger" type="button" @click="remove">{{ $t('debug.delete') }}</button>
          </div>
        </div>
        <div class="sx-panel-body">
          <p v-if="session.summary.unclosed" class="sx-bad" role="status"><b>{{ $t('debug.unclosed') }}</b>: {{ $t('debug.unclosed_desc') }}</p>
          <dl class="debug-facts">
            <template v-for="fact in facts" :key="fact[0]">
              <dt>{{ fact[0] }}</dt><dd>{{ fact[1] }}</dd>
            </template>
          </dl>
        </div>
      </section>

      <section class="sx-panel">
        <div class="sx-panel-head"><h2>{{ $t('debug.worst') }}</h2></div>
        <div class="sx-panel-body">
          <p v-if="!session.summary.worst.length" class="sx-hint">{{ $t('debug.no_worst') }}</p>
          <ul class="debug-worst">
            <li v-for="moment in session.summary.worst" :key="moment.field + moment.t">
              <button type="button" class="debug-jump" @click="cursor = moment.t">
                {{ $t('debug.worst_' + moment.field) }}: <b>{{ moment.value }}</b> {{ $t('debug.at') }} {{ elapsed(moment.t) }}
              </button>
              <span v-if="moment.field !== 'gap_ms' && Number.isFinite(moment.gap_ms)" class="ms-2">{{ $t('debug.gap', { ms: moment.gap_ms }) }}</span>
              <span v-if="!moment.changes.length" class="sx-hint ms-2">{{ $t('debug.no_changes') }}</span>
              <ul>
                <li v-for="(change, index) in moment.changes" :key="index" class="sx-mono">{{ describe(change) }}</li>
              </ul>
            </li>
          </ul>
        </div>
      </section>

      <section class="sx-panel">
        <div class="sx-panel-head">
          <h2>{{ $t('debug.charts') }}</h2>
          <p class="sx-hint">{{ cursor === null ? $t('debug.charts_hint') : elapsed(cursor) }}</p>
        </div>
        <div class="sx-panel-body">
          <DebugChart v-for="chart in charts" :key="chart.id" :title="$t('debug.chart_' + chart.id)" :series="chart.series"
                      :start="start" :end="end" :markers="markers" :cursor="cursor" @cursor="cursor = $event"/>
        </div>
      </section>

      <section class="sx-panel">
        <div class="sx-panel-head"><h2>{{ $t('debug.events') }}</h2></div>
        <div class="sx-panel-body">
          <p v-if="!events.length" class="sx-hint">{{ $t('debug.no_events') }}</p>
          <ul class="debug-events">
            <li v-for="(event, index) in events" :key="index">
              <button type="button" class="debug-jump sx-mono" @click="cursor = event.t">{{ elapsed(event.t) }}</button>
              <b :class="{ 'debug-mark-text': event.ev === 'mark' }">{{ eventName(event.ev) }}</b> {{ event.msg || '' }}
            </li>
          </ul>
        </div>
      </section>
    </template>
  </main>
</template>

<script>
import Navbar from './Navbar.vue'
import DebugChart from './DebugChart.vue'
import { apiFetch } from './fetch_utils'

const COLORS = ['#7cd68a', '#ffc22b', '#ff7aa8', '#38bdd6', '#b9a5f3', '#ff9d42']

/**
 * Events of the Equinox debug format with a readable name; others are shown as sent.
 */
const EVENTS = ['stream_start', 'stream_end', 'error', 'reconnect', 'poor_on', 'poor_off', 'docked', 'handheld', 'sleep', 'wake',
  'resolution', 'capacity_test', 'mark', 'bitrate', 'runner_start', 'runner_end', 'menu_open', 'menu_close', 'save_state',
  'load_state', 'resume', 'reset', 'speed']

/**
 * Charts of a session: id, then the series as [line kind, field].
 */
const CHARTS = [
  ['fps', [['s', 'rx_fps'], ['s', 'dec_fps'], ['s', 'shown_fps'], ['h', 'cap_fps'], ['h', 'sent_fps']]],
  ['latency', [['s', 'total_ms'], ['s', 'gap_ms'], ['s', 'host_ms'], ['s', 'recv_ms'], ['s', 'dec_ms'], ['s', 'queue_ms'], ['s', 'render_ms']]],
  ['bitrate', [['s', 'kbps_ask'], ['s', 'kbps_real']]],
  ['network', [['s', 'loss_pct'], ['s', 'net_lost'], ['s', 'rtt_ms'], ['s', 'rtt_var_ms']]],
  ['console', [['s', 'cpu'], ['s', 'temp_c'], ['s', 'bat_pct']]],
  ['clocks', [['s', 'cpu_mhz'], ['s', 'gpu_mhz'], ['s', 'emc_mhz'], ['s', 'dec_mhz']]],
  ['host', [['h', 'cap_ms'], ['h', 'enc_ms']]],
  ['gpu', [['h', 'gpu_pct'], ['h', 'enc_pct']]],
  ['runner', [['r', 'game_fps'], ['r', 'frame_ms'], ['r', 'frame_ms_max'], ['r', 'cpu']]],
]

export default {
  components: {
    Navbar,
    DebugChart,
  },
  inject: ['i18n'],
  data() {
    return {
      sessions: [],
      session: null,
      cursor: null,
      error: '',
    }
  },
  computed: {
    id() {
      return this.$route.query.session || ''
    },
    timed() {
      return (this.session?.lines || []).filter(line => Number.isFinite(line.t) && line.t > 0).sort((a, b) => a.t - b.t)
    },
    start() {
      return this.timed.length ? this.timed[0].t : 0
    },
    end() {
      return this.timed.length ? this.timed[this.timed.length - 1].t : 0
    },
    events() {
      return this.timed.filter(line => line.k === 'e')
    },
    markers() {
      return this.events.map(event => ({
        t: event.t,
        label: `${this.elapsed(event.t)} ${this.eventName(event.ev)} ${event.msg || ''}`,
        mark: event.ev === 'mark',
      }))
    },
    charts() {
      return CHARTS.map(([id, fields]) => ({
        id,
        series: fields.map(([kind, field], index) => ({
          label: this.i18n.t('debug.field_' + field),
          color: COLORS[index % COLORS.length],
          points: this.timed.filter(line => line.k === kind).map(line => [line.t, this.number(line[field])]).filter(point => point[1] !== null),
        })).filter(line => line.points.length),
      })).filter(chart => chart.series.length)
    },
    facts() {
      const info = this.timed.find(line => line.k === 'info') || {}
      const host = this.timed.find(line => line.k === 'h' && line.solstice) || {}
      const v = info.video
      const video = v ? [
        v.w && v.h ? this.i18n.t('debug.video_size', { w: v.w, h: v.h }) : null,
        v.fps ? this.i18n.t('debug.video_fps', { fps: v.fps }) : null,
        v.codec,
        v.kbps ? this.i18n.t('debug.video_kbps', { kbps: v.kbps }) : null,
        v.hdr ? this.i18n.t('debug.video_hdr') : null,
        ['hw', 'sw'].includes(v.decoder) ? this.i18n.t('debug.decoder_' + v.decoder) : null,
        Number.isFinite(v.queue) ? this.i18n.t('debug.queue', { frames: v.queue }) : null,
        typeof v.handheld === 'boolean' ? this.i18n.t(v.handheld ? 'debug.ev_handheld' : 'debug.ev_docked') : null,
      ].filter(Boolean).join(', ') : null
      const summary = this.session.summary
      return [
        [this.i18n.t('debug.client'), host.client || info.client],
        [this.i18n.t('debug.duration'), this.duration(this.start, this.end)],
        ['Equinox', info.equinox],
        ['Solstice', host.solstice],
        [this.i18n.t('debug.console'), [info.model, info.fw].filter(Boolean).join(' ')],
        [this.i18n.t('debug.video'), video],
        [this.i18n.t('debug.avg_shown_fps'), summary.avg_shown_fps],
        [this.i18n.t('debug.avg_total_ms'), summary.avg_total_ms],
        [this.i18n.t('debug.avg_kbps_real'), summary.avg_kbps_real],
        [this.i18n.t('debug.net_lost'), summary.net_lost],
        [this.i18n.t('debug.marks'), summary.marks],
      ].filter(fact => fact[1] !== undefined && fact[1] !== null && fact[1] !== '')
    },
  },
  watch: {
    id: {
      handler() {
        this.load()
      },
      immediate: true,
    },
  },
  methods: {
    /**
     * Load the list of sessions, or the open session.
     */
    async load() {
      this.error = ''
      this.session = null
      this.cursor = null
      try {
        const response = await apiFetch(this.id ? `./api/debug/sessions/${encodeURIComponent(this.id)}` : './api/debug/sessions')
        if (!response.ok) {
          throw new Error(`HTTP ${response.status}`)
        }
        const body = await response.json()
        if (this.id) {
          this.session = body
        } else {
          this.sessions = body.sessions || []
        }
      } catch (error) {
        console.error('Failed to load debug sessions', error)
        this.error = this.i18n.t('debug.load_failure')
      }
    },

    /**
     * Delete the open session after asking.
     */
    async remove() {
      if (!globalThis.confirm(this.i18n.t('debug.delete_confirm'))) {
        return
      }
      const response = await apiFetch(`./api/debug/sessions/${encodeURIComponent(this.id)}`, { method: 'DELETE' })
      if (response.ok) {
        this.$router.push({ query: {} })
      } else {
        this.error = this.i18n.t('debug.delete_failure')
      }
    },

    number(value) {
      if (Array.isArray(value)) {
        const values = value.filter(Number.isFinite)
        return values.length ? Math.round(values.reduce((a, b) => a + b, 0) / values.length) : null
      }
      return Number.isFinite(value) ? value : null
    },
    date(t) {
      return Number.isFinite(t) && t > 0 ? new Date(t).toLocaleString() : '-'
    },
    duration(start, end) {
      if (!Number.isFinite(start) || !Number.isFinite(end)) {
        return '-'
      }
      const seconds = Math.max(0, Math.round((end - start) / 1000))
      return `${Math.floor(seconds / 60)}:${String(seconds % 60).padStart(2, '0')}`
    },
    elapsed(t) {
      return `+${this.duration(this.start, t)} (${new Date(t).toLocaleTimeString()})`
    },
    size(bytes) {
      return bytes >= 1048576 ? this.i18n.t('debug.size_mb', { size: (bytes / 1048576).toFixed(1) }) : this.i18n.t('debug.size_kb', { size: Math.ceil(bytes / 1024) })
    },
    eventName(ev) {
      return EVENTS.includes(ev) ? this.i18n.t('debug.ev_' + ev) : ev || '?'
    },
    value(value) {
      return typeof value === 'boolean' ? this.i18n.t(value ? 'debug.yes' : 'debug.no') : value
    },
    describe(change) {
      if (change.event !== undefined) {
        return `${this.i18n.t('debug.event')} ${this.eventName(change.event)}${change.msg ? ': ' + change.msg : ''}, ${this.elapsed(change.t)}`
      }
      return `${this.i18n.t('debug.field_' + change.field)}: ${this.value(change.from)} → ${this.value(change.to)}`
    },
  },
}
</script>
