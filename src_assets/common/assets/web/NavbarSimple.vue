<template>
  <header class="top">
    <span class="brand"><Mark/>Solstice</span>
    <ThemeToggle class="ms-auto"/>
  </header>
</template>

<script setup>
import Mark from './Mark.vue'
import ThemeToggle from './ThemeToggle.vue'
import { paint } from './look'

paint('/welcome')
</script>
