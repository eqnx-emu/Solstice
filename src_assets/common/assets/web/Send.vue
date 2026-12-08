<template>
  <Navbar></Navbar>
  <main id="content" class="container sx-page">
    <div class="sx-page-header">
      <div>
        <h1>{{ $t('send.title') }}</h1>
        <p class="sx-hint">{{ $t('send.desc') }}</p>
      </div>
    </div>

    <div class="sx-panel mb-4">
      <div class="sx-panel-body">
        <div v-if="devices.length === 0" class="text-muted">{{ $t('send.no_devices') }}</div>
        <template v-else>
          <div class="mb-3">
            <label for="send-device" class="form-label">{{ $t('send.device') }}</label>
            <select id="send-device" class="form-select" v-model="deviceUuid">
              <option v-for="device in devices" :key="device.uuid" :value="device.uuid">{{ device.name }}</option>
            </select>
            <div class="form-text" v-if="device && device.consoles.length === 0">{{ $t('send.no_consoles') }}</div>
          </div>

          <label for="send-path" class="form-label">{{ $t('send.file') }}</label>
          <div class="input-group mb-2">
            <input id="send-path" type="text" class="form-control monospace" v-model="typedPath"
              @keyup.enter="navigate(typedPath)" />
            <button class="btn btn-secondary" type="button" @click="navigate(typedPath)">{{ $t('send.go') }}</button>
            <button class="btn btn-secondary" type="button" :disabled="loading || parentPath === currentPath"
              @click="navigate(parentPath)">{{ $t('send.up') }}</button>
          </div>
          <div class="list-group mb-3 send-browser">
            <div v-if="loading" class="list-group-item text-muted">{{ $t('send.loading') }}</div>
            <div v-else-if="entries.length === 0" class="list-group-item text-muted">{{ $t('send.empty') }}</div>
            <button v-else v-for="entry in entries" :key="entry.path" type="button"
              class="list-group-item list-group-item-action text-truncate"
              :class="{ active: selectedPath === entry.path }" @click="select(entry)" @dblclick="activate(entry)">
              {{ entry.type === 'directory' ? '📁' : '📄' }} {{ entry.name }}
            </button>
          </div>

          <div class="row g-2 align-items-end">
            <div class="col-md-5" v-if="selectedPath && !isPackage">
              <label for="send-console" class="form-label">{{ $t('send.console') }}</label>
              <select id="send-console" class="form-select" v-model="consoleSlug">
                <option value="">{{ guessed ? $t('send.console_auto', { name: consoleName(guessed) }) : $t('send.console_pick') }}</option>
                <option v-for="c in device ? device.consoles : []" :key="c.slug" :value="c.slug">{{ c.name }}</option>
              </select>
            </div>
            <div class="col-md-5" v-if="selectedPath && isPackage">
              <div class="form-text">{{ $t('send.package') }}</div>
            </div>
            <div class="col-md-auto">
              <button class="btn btn-primary" type="button" :disabled="!canSend || sending" @click="send">
                {{ sending ? $t('send.sending') : $t('send.send') }}
              </button>
            </div>
          </div>
          <div class="alert alert-danger my-3" v-if="error">{{ error }}</div>
        </template>
      </div>
    </div>

    <h2 class="h5">{{ $t('send.queue') }}</h2>
    <div class="sx-panel">
      <div class="sx-panel-body">
        <p class="sx-hint">{{ $t('send.queue_desc') }}</p>
        <div v-if="items.length === 0" class="text-muted">{{ $t('send.queue_empty') }}</div>
        <table v-else class="table align-middle mb-0">
          <thead>
            <tr>
              <th>{{ $t('send.file') }}</th>
              <th>{{ $t('send.device') }}</th>
              <th>{{ $t('send.size') }}</th>
              <th>{{ $t('send.state') }}</th>
              <th></th>
            </tr>
          </thead>
          <tbody>
            <tr v-for="item in items" :key="item.id">
              <td class="text-break">{{ item.name }} <span class="text-muted small">({{ item.console }})</span></td>
              <td>{{ deviceName(item.client) }}</td>
              <td>{{ sizeText(item.size) }}</td>
              <td>
                {{ $t('send.state_' + item.state) }}
                <div class="small text-muted" v-if="item.message">{{ item.message }}</div>
              </td>
              <td class="text-end">
                <button class="btn btn-sm btn-outline-danger" type="button" @click="remove(item)">
                  {{ item.state === 'queued' || item.state === 'preparing' ? $t('_common.cancel') : $t('send.clear') }}
                </button>
              </td>
            </tr>
          </tbody>
        </table>
      </div>
    </div>
  </main>
</template>

<script>
  import Navbar from './Navbar.vue'
  import { apiFetch } from './fetch_utils'

  // Extensions more than one console reads: the user picks the console.
  const AMBIGUOUS = ['.bin', '.iso', '.chd', '.zip', '.7z', '.cue', '.img']

  function extensionOf(path) {
    const name = path.split(/[\\/]/).pop()
    const dot = name.lastIndexOf('.')
    return dot < 0 ? '' : name.substring(dot).toLowerCase()
  }

  export default {
    components: {
      Navbar,
    },
    data() {
      return {
        devices: [],
        deviceUuid: '',
        items: [],
        currentPath: '',
        parentPath: '',
        typedPath: '',
        selectedPath: '',
        entries: [],
        loading: false,
        consoleSlug: '',
        sending: false,
        error: '',
        timer: null,
      }
    },
    computed: {
      device() {
        return this.devices.find(d => d.uuid === this.deviceUuid) || null
      },
      isPackage() {
        const ext = extensionOf(this.selectedPath)
        return ext === '.nsp' || ext === '.nsz'
      },
      // The console told by the extension, or '' when none or several read it.
      guessed() {
        const ext = extensionOf(this.selectedPath)
        if (!this.device || !ext || AMBIGUOUS.includes(ext)) return ''
        const found = this.device.consoles.filter(c => c.extensions.includes(ext))
        return found.length === 1 ? found[0].slug : ''
      },
      canSend() {
        return this.device && this.selectedPath && (this.isPackage || this.consoleSlug || this.guessed)
      },
    },
    async mounted() {
      await this.loadDevices()
      await this.loadQueue()
      await this.navigate('')
      // The Switch takes items while this page is open: the states follow.
      this.timer = setInterval(() => this.loadQueue(), 5000)
    },
    unmounted() {
      clearInterval(this.timer)
    },
    methods: {
      async loadDevices() {
        const response = await fetch('./api/send/devices')
        if (!response.ok) return
        const data = await response.json()
        this.devices = data.devices || []
        if (!this.device && this.devices.length > 0) {
          const withConsoles = this.devices.find(d => d.consoles.length > 0)
          this.deviceUuid = (withConsoles || this.devices[0]).uuid
        }
      },
      async loadQueue() {
        const response = await fetch('./api/send/queue')
        if (!response.ok) return
        const data = await response.json()
        this.items = (data.items || []).slice().reverse()
      },
      async navigate(path) {
        this.loading = true
        this.error = ''
        const params = new URLSearchParams({ type: 'file' })
        if (path) params.set('path', path)
        try {
          const response = await fetch(`./api/browse?${params.toString()}`)
          const data = await response.json()
          if (!response.ok) throw new Error(data.error || 'Browse failed')
          this.currentPath = data.path ?? ''
          this.parentPath = data.parent ?? ''
          this.entries = data.entries ?? []
          this.typedPath = data.path ?? ''
          this.selectedPath = ''
        } catch (err) {
          this.error = err.message
        } finally {
          this.loading = false
        }
      },
      select(entry) {
        if (entry.type === 'directory') {
          this.navigate(entry.path)
          return
        }
        this.selectedPath = entry.path
        this.typedPath = entry.path
        this.consoleSlug = ''
      },
      activate(entry) {
        this.select(entry)
      },
      consoleName(slug) {
        const c = this.device ? this.device.consoles.find(x => x.slug === slug) : null
        return c ? c.name : slug
      },
      deviceName(uuid) {
        const d = this.devices.find(x => x.uuid === uuid)
        return d ? d.name : uuid
      },
      sizeText(bytes) {
        if (bytes >= 1e9) return (bytes / 1e9).toFixed(2) + ' GB'
        if (bytes >= 1e6) return (bytes / 1e6).toFixed(1) + ' MB'
        return Math.max(1, Math.round(bytes / 1e3)) + ' KB'
      },
      async send() {
        this.sending = true
        this.error = ''
        try {
          const response = await apiFetch('./api/send/queue', {
            method: 'POST',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({
              uuid: this.deviceUuid,
              path: this.selectedPath,
              console: this.isPackage ? '' : (this.consoleSlug || this.guessed),
            }),
          })
          const data = await response.json()
          if (!response.ok || !data.status) {
            this.error = data.error === 'ambiguous' ? this.$t('send.error_console') : (data.error || this.$t('send.error'))
            return
          }
          this.selectedPath = ''
          await this.loadQueue()
        } catch (err) {
          this.error = err.message
        } finally {
          this.sending = false
        }
      },
      async remove(item) {
        await apiFetch(`./api/send/queue/${item.id}`, { method: 'DELETE' })
        await this.loadQueue()
      },
    },
  }
</script>

<style scoped>
  .send-browser {
    max-height: 22rem;
    overflow-y: auto;
  }
</style>
