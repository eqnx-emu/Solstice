<template>
  <figure class="debug-chart">
    <figcaption>
      <b>{{ title }}</b>
      <span v-for="line in series" :key="line.label" class="debug-key">
        <i :style="{ background: line.color }"></i>{{ line.label }}
        <span class="sx-mono">{{ valueAt(line) }}</span>
      </span>
    </figcaption>
    <svg :viewBox="`0 0 ${width} ${height}`" role="img" :aria-label="title"
         @mousemove="move" @click="move">
      <line v-for="tick in ticks" :key="tick" :x1="left" :x2="width" :y1="y(tick)" :y2="y(tick)" class="debug-grid"/>
      <text v-for="tick in ticks" :key="'l' + tick" :x="left - 6" :y="y(tick) + 5" text-anchor="end">{{ tick }}</text>
      <g v-for="marker in markers" :key="marker.t + marker.label">
        <line :x1="x(marker.t)" :x2="x(marker.t)" :y1="top" :y2="bottom"
              :class="marker.mark ? 'debug-mark' : 'debug-event'"><title>{{ marker.label }}</title></line>
      </g>
      <polyline v-for="(path, index) in paths" :key="index" :points="path.points" :stroke="path.color"
                fill="none" stroke-width="2" vector-effect="non-scaling-stroke"/>
      <line v-if="cursor !== null" :x1="x(cursor)" :x2="x(cursor)" :y1="top" :y2="bottom" class="debug-cursor"/>
    </svg>
  </figure>
</template>

<script>
/**
 * One chart of a debug session: lines over time, events as vertical markers, and the values under the cursor.
 */
export default {
  props: {
    title: { type: String, required: true },
    series: { type: Array, required: true },
    start: { type: Number, required: true },
    end: { type: Number, required: true },
    markers: { type: Array, default: () => [] },
    cursor: { type: Number, default: null },
  },
  emits: ['cursor'],
  data() {
    return { width: 1000, height: 180, left: 48, top: 8, bottom: 172 }
  },
  computed: {
    max() {
      let max = 0
      for (const line of this.series) {
        for (const [, value] of line.points) {
          max = Math.max(max, value)
        }
      }
      if (max <= 0) {
        return 1
      }
      const step = 10 ** Math.floor(Math.log10(max))
      return Math.ceil(max / step) * step
    },
    ticks() {
      return [0, this.max / 2, this.max]
    },
    paths() {
      // A gap of more than 3 seconds without a value breaks the line.
      return this.series.flatMap(line => {
        const parts = []
        let part = []
        let last = null
        for (const [t, value] of line.points) {
          if (last !== null && t - last > 3000) {
            parts.push(part)
            part = []
          }
          part.push(`${this.x(t).toFixed(1)},${this.y(value).toFixed(1)}`)
          last = t
        }
        parts.push(part)
        return parts.filter(p => p.length).map(p => ({ color: line.color, points: p.join(' ') }))
      })
    },
  },
  methods: {
    x(t) {
      const span = Math.max(1, this.end - this.start)
      return this.left + (t - this.start) / span * (this.width - this.left)
    },
    y(value) {
      return this.bottom - value / this.max * (this.bottom - this.top)
    },
    move(event) {
      const box = event.currentTarget.getBoundingClientRect()
      const at = (event.clientX - box.left) / box.width * this.width
      const t = this.start + (at - this.left) / (this.width - this.left) * (this.end - this.start)
      this.$emit('cursor', Math.min(this.end, Math.max(this.start, Math.round(t))))
    },
    valueAt(line) {
      if (this.cursor === null || !line.points.length) {
        return ''
      }
      let low = 0
      let high = line.points.length
      while (low < high) {
        const middle = (low + high) >> 1
        if (line.points[middle][0] <= this.cursor) {
          low = middle + 1
        } else {
          high = middle
        }
      }
      const found = line.points[low - 1]
      return found && this.cursor - found[0] <= 3000 ? found[1] : '-'
    },
  },
}
</script>
