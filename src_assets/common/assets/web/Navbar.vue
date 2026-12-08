<template>
  <button class="skip" type="button" @click="skip">{{ $t('navbar.skip') }}</button>
  <header class="top" :class="{ open }" @keydown.esc="open = false">
    <RouterLink class="brand" to="/"><Mark/>Solstice</RouterLink>
    <button class="tab menu" type="button" :aria-expanded="open" aria-controls="rooms" @click="open = !open">
      {{ open ? $t('_common.close') : $t('navbar.menu') }}
    </button>
    <nav id="rooms" :aria-label="$t('navbar.main_navigation')">
      <RouterLink v-for="item in items" :key="item.to" class="tab" :class="{ on: isActive(item) }"
                  :to="item.to" :aria-current="isActive(item) ? 'page' : null" @click="open = false">
        {{ $t(item.label) }}
      </RouterLink>
      <span class="top-end">
        <ThemeToggle/>
        <RouterLink class="tab" :class="{ on: $route.path === '/password' }" to="/password">{{ $t('navbar.account') }}</RouterLink>
        <button class="tab" type="button" @click="logout">{{ $t('navbar.logout') }}</button>
      </span>
    </nav>
  </header>
  <Notification/>
</template>

<script>
import Mark from './Mark.vue'
import ThemeToggle from './ThemeToggle.vue'
import Notification from './Notification.vue'
import { paint, slide } from './look'

export default {
  components: {
    Mark,
    ThemeToggle,
    Notification,
  },
  data() {
    return {
      open: false,
      // Featured apps live under Applications, so that item stays active there too.
      items: [
        { to: '/', label: 'navbar.home', exact: true },
        { to: '/apps', label: 'navbar.applications', also: ['/featured'] },
        { to: '/pin', label: 'navbar.pairing' },
        { to: '/send', label: 'navbar.send' },
        { to: '/config', label: 'navbar.configuration' },
        { to: '/troubleshooting', label: 'navbar.troubleshoot' },
        { to: '/debug', label: 'navbar.debug' },
      ],
    }
  },
  created() {
    paint(this.$route.path)
    slide(this.items.findIndex(this.isActive) + 1)
  },
  methods: {
    skip() {
      const main = document.getElementById('content')
      main.tabIndex = -1
      main.focus()
    },
    isActive(item) {
      const path = this.$route?.path || ''
      if (item.exact) {
        return path === item.to
      }
      return path.startsWith(item.to) || (item.also || []).some(p => path.startsWith(p))
    },
    logout() {
      const cacheBuster = Date.now().toString()
      const logoutPageUrl = new URL('/logout', globalThis.location.href)
      const request = new XMLHttpRequest()
      const finish = () => {
        globalThis.location.replace(logoutPageUrl.toString())
      }

      request.open('POST', '/api/logout', true, 'sunshine-logout', cacheBuster)
      request.setRequestHeader('Cache-Control', 'no-store')
      request.setRequestHeader('Content-Type', 'application/json')
      request.onload = finish
      request.onerror = finish
      request.ontimeout = finish
      request.timeout = 5000
      request.send()
    }
  }
}
</script>
