<template>
  <Navbar></Navbar>
  <main id="content" class="container sx-page">
    <header class="sx-page-header">
      <div>
        <h1>{{ $t('config.configuration') }}</h1>
        <p class="sx-hint">{{ $t('config.configuration_desc') }}</p>
      </div>
    </header>

    <div class="config-search">
      <label for="config-search" class="visually-hidden">{{ $t('config.search_options') }}</label>
      <input id="config-search" type="search" class="form-control" v-model="searchQuery" autocomplete="off"
             :placeholder="$t('config.search_options')" @keydown.esc="searchQuery = ''"
             @keydown.enter="searchResults[0] && show(searchResults[0])"/>
      <div class="found" v-if="searchQuery" role="status">
        <p v-if="!searchResults.length">{{ $t('config.search_empty', { query: searchQuery }) }}</p>
        <button v-for="option in searchResults" :key="option.key" type="button" @click="show(option)">
          {{ option.label }}<small>{{ option.tab }}</small>
        </button>
      </div>
    </div>

    <div class="form" v-if="config">
      <div class="config-layout">
        <!-- Sidebar navigation -->
        <nav class="config-nav">
          <template v-for="group in groups" :key="group.name">
            <div class="config-nav-heading">{{ group.name }}</div>
            <ul class="config-nav-list">
              <li v-for="tab in group.tabs" :key="tab.id">
                <button type="button" class="nav-link" :class="{ active: tab.id === currentTab }"
                        :aria-current="tab.id === currentTab || null" @click="currentTab = tab.id">
                  <span>{{ $t(tab.nameKey) }}</span>
                  <span class="sx-tag" v-if="changedCount(tab)">{{ $t('config.changed_count', { count: changedCount(tab) }) }}</span>
                </button>
              </li>
            </ul>
          </template>
        </nav>

        <!-- Tab content -->
        <div class="config-content">
      <!-- General Tab -->
      <general
        v-if="currentTab === 'general'"
        :config="config"
        :platform="platform">
      </general>

      <!-- Input Tab -->
      <inputs
        v-if="currentTab === 'input'"
        :config="config"
        :platform="platform">
      </inputs>

      <!-- Audio/Video Tab -->
      <audio-video
        v-if="currentTab === 'av'"
        :config="config"
        :platform="platform"
      >
      </audio-video>

      <!-- Network Tab -->
      <network
        v-if="currentTab === 'network'"
        :config="config"
        :platform="platform">
      </network>

      <!-- Files Tab -->
      <files
        v-if="currentTab === 'files'"
        :config="config"
        :platform="platform">
      </files>

      <!-- Advanced Tab -->
      <advanced
        v-if="currentTab === 'advanced'"
        :config="config"
        :platform="platform">
      </advanced>

      <container-encoders
        :current-tab="currentTab"
        :config="config"
        :platform="platform">
      </container-encoders>
        </div>
      </div>

    </div>

  </main>
      <footer class="floor floor-stick" v-if="config && (dirty || saved)">
        <p role="status">
          <strong v-if="saving">{{ $t('config.saving') }}</strong>
          <strong v-else-if="error">{{ $t('config.save_failed', { error }) }}
            <button v-if="wrongOption" class="btn btn-link" type="button" @click="show(wrongOption)">{{ $t('config.show_option') }}</button>
          </strong>
          <strong v-else-if="dirty">{{ $t('config.unsaved_changes') }}</strong>
          <strong v-else-if="restarted">{{ $t('config.restart_note') }}</strong>
          <strong v-else>{{ $t('config.saved_not_applied') }}</strong>
          <span class="floor-note" v-if="!restarted || dirty">{{ $t('config.apply_note') }}</span>
        </p>
        <template v-if="!restarted || dirty">
          <button class="btn" type="button" @click="save" :disabled="saving || !dirty">{{ $t('_common.save') }}</button>
          <button class="btn btn-primary" type="button" @click="apply" :disabled="saving">{{ $t('config.save_and_apply') }}</button>
        </template>
      </footer>
</template>

<script>
  import { computed, toRaw } from 'vue'
  import Navbar from './Navbar.vue'
  import { slide } from './look'
  import { apiFetch } from './fetch_utils'
  import configTabs from './configs/config_tabs.json'
  import General from './configs/tabs/General.vue'
  import Inputs from './configs/tabs/Inputs.vue'
  import Network from './configs/tabs/Network.vue'
  import Files from './configs/tabs/Files.vue'
  import Advanced from './configs/tabs/Advanced.vue'
  import AudioVideo from './configs/tabs/AudioVideo.vue'
  import ContainerEncoders from './configs/tabs/ContainerEncoders.vue'

  const ENCODER_TAB_IDS = new Set(["nv", "amd", "qsv", "vaapi", "vt", "vulkan", "sw"]);

  /**
   * Compare configuration values without coercing their types.
   *
   * @param {*} value Configured value.
   * @param {*} defaultValue Default value for the option.
   * @returns {boolean} Whether both values have the same type and contents.
   */
  function configValuesEqual(value, defaultValue) {
    if (Object.is(value, defaultValue)) {
      return true;
    }
    if (typeof value !== typeof defaultValue || value === null || defaultValue === null || typeof value !== 'object') {
      return false;
    }
    if (Array.isArray(value) !== Array.isArray(defaultValue)) {
      return false;
    }

    const valueKeys = Object.keys(value);
    const defaultKeys = Object.keys(defaultValue);
    return valueKeys.length === defaultKeys.length && valueKeys.every(key =>
      Object.hasOwn(defaultValue, key) && configValuesEqual(value[key], defaultValue[key])
    );
  }

  export default {
    components: {
      Navbar,
      General,
      Inputs,
      Network,
      Files,
      Advanced,
      // They will be accessible via audio-video, container-encoders only.
      AudioVideo,
      ContainerEncoders,
    },
    data() {
      return {
        platform: "",
        saved: false,
        saving: false,
        error: null,
        restarted: false,
        config: null,
        currentTab: "general",
        savedSnapshot: null,
        searchQuery: "",
        hashChangeHandler: null,
        // Keep a private copy because platform filtering replaces this array at runtime.
        tabs: structuredClone(configTabs),
      };
    },
    provide() {
       return {
         platform: computed(() => this.platform),
         searchQuery: computed(() => this.searchQuery),
       }
    },
    computed: {
      /** Whether the form differs from what the server last returned or accepted. */
      dirty() {
        return this.config !== null && this.savedSnapshot !== null && JSON.stringify(this.config) !== this.savedSnapshot;
      },
      /** Option that the server names, in quotes, in its answer to a failed save. */
      wrongOption() {
        return this.allConfigOptions.find(option => this.error.includes(`'${option.key}'`));
      },
      groups() {
        const pick = ids => ids.map(id => this.tabs.find(tab => tab.id === id)).filter(Boolean);
        return [
          { name: this.$t('config.category_group_basic'), tabs: pick(['general', 'input', 'av', 'network']) },
          { name: this.$t('config.encoders'), tabs: this.tabs.filter(tab => ENCODER_TAB_IDS.has(tab.id)) },
          { name: this.$t('config.category_advanced'), tabs: pick(['advanced', 'files']) },
        ];
      },
      allConfigOptions() {
        const options = [];
        this.tabs.forEach(tab => {
          Object.keys(tab.options).forEach(key => {
            options.push({
              key: key,
              label: this.$t(`config.${key}`),
              tab: this.$t(tab.nameKey),
              tabId: tab.id
            });
          });
        });
        return options;
      },
      searchResults() {
        if (!this.searchQuery) return [];
        const plain = text => text.normalize('NFD').replaceAll(/[\u0300-\u036f]/g, '').toLowerCase();
        const query = plain(this.searchQuery);
        const named = this.allConfigOptions.filter(option => !option.label.startsWith('config.'));
        const inName = named.filter(option => plain(option.label).includes(query));
        const inHelp = named.filter(option => {
          const help = this.$t(`config.${option.key}_desc`);
          return !inName.includes(option) && !help.startsWith('config.') && plain(help).includes(query);
        });
        return [...inName, ...inHelp].slice(0, 12);
      }
    },
    watch: {
      currentTab() {
        this.moveName();
      },
    },
    created() {
      fetch("./api/config")
        .then((r) => r.json())
        .then((r) => {
          this.config = r;
          this.platform = this.config.platform;

          if (this.platform === "windows") {
            this.tabs = this.tabs.filter((el) => {
              return el.id !== "vt" && el.id !== "vaapi" && el.id !== "vulkan";
            });
          }
          if (this.platform === "freebsd" || this.platform === "linux") {
            this.tabs = this.tabs.filter((el) => {
              return el.id !== "amd" && el.id !== "qsv" && el.id !== "vt";
            });
          }
          if (this.platform === "macos") {
            this.tabs = this.tabs.filter((el) => {
              return el.id !== "amd" && el.id !== "nv" && el.id !== "qsv" && el.id !== "vaapi" && el.id !== "vulkan";
            });
          }

          // remove values we don't want in the config file
          delete this.config.platform;
          delete this.config.status;
          delete this.config.version;

          // Parse the special options before population if available
          const specialOptions = ["dd_mode_remapping", "global_prep_cmd"]
          for (const optionKey of specialOptions) {
            if (this.config.hasOwnProperty(optionKey)) {
              this.config[optionKey] = JSON.parse(this.config[optionKey]);
            }
          }

          // Populate default values from tabs options
          this.tabs.forEach(tab => {
            Object.keys(tab.options).forEach(optionKey => {
              if (this.config[optionKey] === undefined) {
                // Make sure to copy by value
                this.config[optionKey] = structuredClone(toRaw(tab.options[optionKey]));
              }
            });
          });
          this.savedSnapshot = JSON.stringify(this.config);
        });
    },
    methods: {
      /** Count options in a tab that differ from Sunshine's defaults. */
      changedCount(tab) {
        if (!this.config) {
          return 0;
        }
        return Object.keys(tab.options).filter(key => !configValuesEqual(this.config[key], tab.options[key])).length;
      },
      forceUpdate() {
        this.$forceUpdate()
      },
      moveName() {
        slide(this.groups.flatMap(group => group.tabs).findIndex(tab => tab.id === this.currentTab) + 1);
      },
      serialize() {
        return structuredClone(toRaw(this.config));
      },
      save() {
        this.saved = false;
        this.restarted = false;
        this.error = null;
        this.saving = true;
        const snapshot = JSON.stringify(this.config);

        // create a temp copy of this.config to use for the post request
        let config = this.serialize();

        // delete default values from this.config
        this.tabs.forEach(tab => {
          Object.keys(tab.options).forEach(optionKey => {
            if (configValuesEqual(config[optionKey], tab.options[optionKey])) {
              delete config[optionKey]
            }
          });
        });

        return apiFetch("./api/config", {
          method: "POST",
          headers: {
            'Content-Type': 'application/json'
          },
          body: JSON.stringify(config),
        }).then(async (r) => {
          if (r.status === 200) {
            this.saved = true
            this.savedSnapshot = snapshot
            return this.saved
          }
          else {
            const body = await r.json().catch(() => ({}))
            this.error = body.error || `HTTP ${r.status}`
            return false
          }
        }).catch((e) => {
          this.error = e.message
          return false
        }).finally(() => {
          this.saving = false
        });
      },
      apply() {
        this.saved = this.restarted = false;
        let saved = this.save();

        saved.then((result) => {
          if (result === true) {
            this.restarted = true;
            setTimeout(() => {
              this.saved = this.restarted = false;
            }, 5000);
            apiFetch("./api/restart", {
              method: "POST",
              headers: {
                "Content-Type": "application/json"
              }
            });
          }
        });
      },
      show(option) {
        this.currentTab = option.tabId;
        this.searchQuery = '';
        this.$nextTick(() => {
          const field = document.getElementById(option.key);
          const row = field?.closest('.mb-3') || field;
          row?.scrollIntoView({ block: 'center' });
          row?.classList.add('config-search-highlight');
          setTimeout(() => row?.classList.remove('config-search-highlight'), 2500);
          field?.focus({ preventScroll: true });
        });
      },
    },
    mounted() {
      // Handle hashchange events
      this.hashChangeHandler = () => {
        let hash = window.location.hash;
        if (hash) {
          // remove the # from the hash
          let stripped_hash = hash.substring(1);

          this.tabs.forEach(tab => {
            Object.keys(tab.options).forEach(key => {
              if (tab.id === stripped_hash || key === stripped_hash) {
                this.currentTab = tab.id;
              }
              if (key === stripped_hash) {
                // sleep for 2 seconds to allow the page to load
                setTimeout(() => {
                  let element = document.getElementById(stripped_hash);
                  if (element) {
                    window.location.hash = hash;
                  }
                }, 2000);
              }

              if (this.currentTab === tab.id) {
                // stop looping
                return true;
              }
            });
          });
        }
      };

      // Call handleHash for the initial load
      this.hashChangeHandler();
      this.moveName();

      // Add hashchange event listener
      window.addEventListener("hashchange", this.hashChangeHandler);
    },
    beforeUnmount() {
      window.removeEventListener("hashchange", this.hashChangeHandler);
    },
  }
</script>
