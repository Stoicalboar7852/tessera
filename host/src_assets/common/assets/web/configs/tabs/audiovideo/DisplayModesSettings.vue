<script setup>
import { ref } from 'vue'
import Checkbox from '../../../Checkbox.vue'
const props = defineProps({
  platform: String,
  config: Object,
})
const config = ref(props.config)
</script>

<template>
  <!--max_bitrate-->
  <div class="mb-3">
    <label for="max_bitrate" class="form-label">{{ $t("config.max_bitrate") }}</label>
    <input type="number" class="form-control" id="max_bitrate" placeholder="0" v-model="config.max_bitrate" />
    <div class="form-text">{{ $t("config.max_bitrate_desc") }}</div>
  </div>

  <!--minimum_fps_target-->
  <div class="mb-3">
    <label for="minimum_fps_target" class="form-label">{{ $t("config.minimum_fps_target") }}</label>
    <input type="number" min="0" max="1000" class="form-control" id="minimum_fps_target" placeholder="0" v-model="config.minimum_fps_target" />
    <div class="form-text">{{ $t("config.minimum_fps_target_desc") }}</div>
  </div>

  <!-- [fork] Tessera: multi-display streaming -->
  <template v-if="platform === 'windows'">
    <!--tessera_max_streams-->
    <div class="mb-3">
      <label for="tessera_max_streams" class="form-label">{{ $t("config.tessera_max_streams") }}</label>
      <input type="number" min="1" max="4" class="form-control" id="tessera_max_streams" placeholder="4" v-model="config.tessera_max_streams" />
      <div class="form-text">{{ $t("config.tessera_max_streams_desc") }}</div>
    </div>

    <!--tessera_display_source-->
    <div class="mb-3">
      <label for="tessera_display_source" class="form-label">{{ $t("config.tessera_display_source") }}</label>
      <select id="tessera_display_source" class="form-select" v-model="config.tessera_display_source">
        <option value="virtual">{{ $t("config.tessera_display_source_virtual") }}</option>
        <option value="physical">{{ $t("config.tessera_display_source_physical") }}</option>
      </select>
      <div class="form-text">{{ $t("config.tessera_display_source_desc") }}</div>
    </div>

    <!--tessera_make_primary-->
    <Checkbox class="mb-3"
              id="tessera_make_primary"
              locale-prefix="config"
              v-model="config.tessera_make_primary"
              default="true"
    ></Checkbox>

    <!--tessera_blank_monitors (Phase 4)-->
    <div class="mb-3">
      <label for="tessera_blank_monitors" class="form-label">{{ $t("config.tessera_blank_monitors") }}</label>
      <select id="tessera_blank_monitors" class="form-select" v-model="config.tessera_blank_monitors">
        <option value="off">{{ $t("config.tessera_when_asked") }}</option>
        <option value="on">{{ $t("config.tessera_always") }}</option>
        <option value="never">{{ $t("config.tessera_never") }}</option>
      </select>
      <div class="form-text">{{ $t("config.tessera_blank_monitors_desc") }}</div>
    </div>

    <!--tessera_lock_input (Phase 4)-->
    <div class="mb-3">
      <label for="tessera_lock_input" class="form-label">{{ $t("config.tessera_lock_input") }}</label>
      <select id="tessera_lock_input" class="form-select" v-model="config.tessera_lock_input">
        <option value="off">{{ $t("config.tessera_when_asked") }}</option>
        <option value="on">{{ $t("config.tessera_always") }}</option>
        <option value="never">{{ $t("config.tessera_never") }}</option>
      </select>
      <div class="form-text">{{ $t("config.tessera_lock_input_desc") }}</div>
    </div>

    <!--tessera_local_user_minutes (Phase 4)-->
    <div class="mb-3">
      <label for="tessera_local_user_minutes" class="form-label">{{ $t("config.tessera_local_user_minutes") }}</label>
      <input type="number" min="0" max="60" class="form-control" id="tessera_local_user_minutes" placeholder="5" v-model="config.tessera_local_user_minutes" />
      <div class="form-text">{{ $t("config.tessera_local_user_minutes_desc") }}</div>
    </div>

    <!--tessera_input_policy (Phase 5)-->
    <div class="mb-3">
      <label for="tessera_input_policy" class="form-label">{{ $t("config.tessera_input_policy") }}</label>
      <select id="tessera_input_policy" class="form-select" v-model="config.tessera_input_policy">
        <option value="shared">{{ $t("config.tessera_input_policy_shared") }}</option>
        <option value="confined">{{ $t("config.tessera_input_policy_confined") }}</option>
      </select>
      <div class="form-text">{{ $t("config.tessera_input_policy_desc") }}</div>
    </div>

    <!--tessera_join_placement (Phase 5)-->
    <div class="mb-3">
      <label for="tessera_join_placement" class="form-label">{{ $t("config.tessera_join_placement") }}</label>
      <select id="tessera_join_placement" class="form-select" v-model="config.tessera_join_placement">
        <option value="right">{{ $t("config.tessera_join_placement_right") }}</option>
        <option value="left">{{ $t("config.tessera_join_placement_left") }}</option>
        <option value="below">{{ $t("config.tessera_join_placement_below") }}</option>
      </select>
      <div class="form-text">{{ $t("config.tessera_join_placement_desc") }}</div>
    </div>

    <!--tessera_join_audio (Phase 5)-->
    <Checkbox class="mb-3"
              id="tessera_join_audio"
              locale-prefix="config"
              v-model="config.tessera_join_audio"
              default="false"
    ></Checkbox>
  </template>
</template>

<style scoped>
.ms-item {
  background-color: var(--bs-dark-bg-subtle);
  font-size: 12px;
  font-weight: bold;
}
</style>
