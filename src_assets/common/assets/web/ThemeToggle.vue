<template>
  <label class="theme"><span class="visually-hidden">{{ $t('navbar.toggle_theme') }}</span>
    <select :value="theme" @change="choose($event.target.value)">
      <option value="auto">{{ $t('navbar.theme_auto') }}</option>
      <option value="random">{{ $t('navbar.theme_random') }}</option>
      <optgroup v-for="(ids, group) in themes" :key="group"
                :label="group === 'equinox' ? 'Equinox' : $t('navbar.theme_group_' + group)">
        <option v-for="id in ids" :key="id" :value="id">{{ $t('navbar.theme_' + id.replaceAll('-', '_')) }}</option>
      </optgroup>
    </select>
  </label>
</template>

<script setup>
import { ref } from 'vue'
import { getPreferredTheme, pickRandomTheme, setStoredTheme, themes } from './theme'

const theme = ref(getPreferredTheme())

/**
 * @brief Apply and remember a theme.
 *
 * @param {string} id Theme identifier, or `random`.
 */
function choose(id) {
  theme.value = id === 'random' ? pickRandomTheme() : id
  setStoredTheme(theme.value)
}
</script>
