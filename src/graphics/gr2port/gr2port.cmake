# SPDX-FileCopyrightText: Copyright 2026 GR2port
# SPDX-License-Identifier: GPL-2.0-or-later

target_sources(gr2port PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/camera_follow.cpp
    ${CMAKE_CURRENT_LIST_DIR}/camera_follow.h
    ${CMAKE_CURRENT_LIST_DIR}/camera_reach.cpp
    ${CMAKE_CURRENT_LIST_DIR}/camera_reach.h
    ${CMAKE_CURRENT_LIST_DIR}/capture.cpp
    ${CMAKE_CURRENT_LIST_DIR}/capture.h
    ${CMAKE_CURRENT_LIST_DIR}/capture_boxes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/capture_boxes.h
    ${CMAKE_CURRENT_LIST_DIR}/capture_layout.h
    ${CMAKE_CURRENT_LIST_DIR}/capture_math.h
    ${CMAKE_CURRENT_LIST_DIR}/capture_writer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/capture_writer.h
    ${CMAKE_CURRENT_LIST_DIR}/character_glass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/character_glass.h
    ${CMAKE_CURRENT_LIST_DIR}/contours.cpp
    ${CMAKE_CURRENT_LIST_DIR}/contours.h
    ${CMAKE_CURRENT_LIST_DIR}/deformers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/deformers.h
    ${CMAKE_CURRENT_LIST_DIR}/device.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_counts.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_counts.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_crash.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_crash.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_marks.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_marks.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_outside.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_outside.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_stacks.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_stacks.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_system.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_system.h
    ${CMAKE_CURRENT_LIST_DIR}/catcher_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/catcher_test.h
    ${CMAKE_CURRENT_LIST_DIR}/device_lost.cpp
    ${CMAKE_CURRENT_LIST_DIR}/device_lost.h
    ${CMAKE_CURRENT_LIST_DIR}/device.h
    ${CMAKE_CURRENT_LIST_DIR}/episode_menu.cpp
    ${CMAKE_CURRENT_LIST_DIR}/episode_menu.h
    ${CMAKE_CURRENT_LIST_DIR}/exit_rows.cpp
    ${CMAKE_CURRENT_LIST_DIR}/exit_rows.h
    ${CMAKE_CURRENT_LIST_DIR}/fault_report.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fault_report.h
    ${CMAKE_CURRENT_LIST_DIR}/effects.cpp
    ${CMAKE_CURRENT_LIST_DIR}/effects.h
    ${CMAKE_CURRENT_LIST_DIR}/enemies.cpp
    ${CMAKE_CURRENT_LIST_DIR}/enemies.h
    ${CMAKE_CURRENT_LIST_DIR}/fog.cpp
    ${CMAKE_CURRENT_LIST_DIR}/fog.h
    ${CMAKE_CURRENT_LIST_DIR}/frame_graph_draws.cpp
    ${CMAKE_CURRENT_LIST_DIR}/frame_graph_draws.h
    ${CMAKE_CURRENT_LIST_DIR}/frame_stats.cpp
    ${CMAKE_CURRENT_LIST_DIR}/frame_stats.h
    ${CMAKE_CURRENT_LIST_DIR}/game_clock.h
    ${CMAKE_CURRENT_LIST_DIR}/game_memory.h
    ${CMAKE_CURRENT_LIST_DIR}/glass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/glass.h
    ${CMAKE_CURRENT_LIST_DIR}/gpu_writes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/gpu_writes.h
    ${CMAKE_CURRENT_LIST_DIR}/gr2port.cpp
    ${CMAKE_CURRENT_LIST_DIR}/gr2port.h
    ${CMAKE_CURRENT_LIST_DIR}/graphics_menu.cpp
    ${CMAKE_CURRENT_LIST_DIR}/graphics_menu.h
    ${CMAKE_CURRENT_LIST_DIR}/growable_table.h
    ${CMAKE_CURRENT_LIST_DIR}/hooks.cpp
    ${CMAKE_CURRENT_LIST_DIR}/hooks.h
    ${CMAKE_CURRENT_LIST_DIR}/imgui_relay.cpp
    ${CMAKE_CURRENT_LIST_DIR}/imgui_relay.h
    ${CMAKE_CURRENT_LIST_DIR}/intel_barriers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/intel_barriers.h
    ${CMAKE_CURRENT_LIST_DIR}/intel_indirect.cpp
    ${CMAKE_CURRENT_LIST_DIR}/intel_indirect.h
    ${CMAKE_CURRENT_LIST_DIR}/intel_preemption.cpp
    ${CMAKE_CURRENT_LIST_DIR}/intel_preemption.h
    ${CMAKE_CURRENT_LIST_DIR}/look.cpp
    ${CMAKE_CURRENT_LIST_DIR}/look.h
    ${CMAKE_CURRENT_LIST_DIR}/loading_tip.cpp
    ${CMAKE_CURRENT_LIST_DIR}/loading_tip.h
    ${CMAKE_CURRENT_LIST_DIR}/low_energy_alert.cpp
    ${CMAKE_CURRENT_LIST_DIR}/low_energy_alert.h
    ${CMAKE_CURRENT_LIST_DIR}/low_latency.cpp
    ${CMAKE_CURRENT_LIST_DIR}/low_latency.h
    ${CMAKE_CURRENT_LIST_DIR}/map_menu.cpp
    ${CMAKE_CURRENT_LIST_DIR}/map_menu.h
    ${CMAKE_CURRENT_LIST_DIR}/memory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/memory.h
    ${CMAKE_CURRENT_LIST_DIR}/menu_kit.cpp
    ${CMAKE_CURRENT_LIST_DIR}/menu_kit.h
    ${CMAKE_CURRENT_LIST_DIR}/menu_settings.cpp
    ${CMAKE_CURRENT_LIST_DIR}/menu_settings.h
    ${CMAKE_CURRENT_LIST_DIR}/merged_draws.cpp
    ${CMAKE_CURRENT_LIST_DIR}/merged_draws.h
    ${CMAKE_CURRENT_LIST_DIR}/mesh_data.cpp
    ${CMAKE_CURRENT_LIST_DIR}/mesh_data.h
    ${CMAKE_CURRENT_LIST_DIR}/meshes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/meshes.h
    ${CMAKE_CURRENT_LIST_DIR}/metaballs.cpp
    ${CMAKE_CURRENT_LIST_DIR}/metaballs.h
    ${CMAKE_CURRENT_LIST_DIR}/mouse_camera.cpp
    ${CMAKE_CURRENT_LIST_DIR}/mouse_camera.h
    ${CMAKE_CURRENT_LIST_DIR}/movies.cpp
    ${CMAKE_CURRENT_LIST_DIR}/movies.h
    ${CMAKE_CURRENT_LIST_DIR}/occlusion_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/occlusion_test.h
    ${CMAKE_CURRENT_LIST_DIR}/out_of_memory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/out_of_memory.h
    ${CMAKE_CURRENT_LIST_DIR}/overlays.cpp
    ${CMAKE_CURRENT_LIST_DIR}/overlays.h
    ${CMAKE_CURRENT_LIST_DIR}/page_sliders.cpp
    ${CMAKE_CURRENT_LIST_DIR}/page_sliders.h
    ${CMAKE_CURRENT_LIST_DIR}/part_hits.cpp
    ${CMAKE_CURRENT_LIST_DIR}/part_hits.h
    ${CMAKE_CURRENT_LIST_DIR}/particle_capture.cpp
    ${CMAKE_CURRENT_LIST_DIR}/particle_capture.h
    ${CMAKE_CURRENT_LIST_DIR}/particle_materials.cpp
    ${CMAKE_CURRENT_LIST_DIR}/particle_materials.h
    ${CMAKE_CURRENT_LIST_DIR}/particle_tables.cpp
    ${CMAKE_CURRENT_LIST_DIR}/particle_tables.h
    ${CMAKE_CURRENT_LIST_DIR}/motion_blur.cpp
    ${CMAKE_CURRENT_LIST_DIR}/motion_blur.h
    ${CMAKE_CURRENT_LIST_DIR}/photo.cpp
    ${CMAKE_CURRENT_LIST_DIR}/photo.h
    ${CMAKE_CURRENT_LIST_DIR}/hud_items.cpp
    ${CMAKE_CURRENT_LIST_DIR}/hud_items.h
    ${CMAKE_CURRENT_LIST_DIR}/hud_parts.cpp
    ${CMAKE_CURRENT_LIST_DIR}/hud_parts.h
    ${CMAKE_CURRENT_LIST_DIR}/photo_tilt.cpp
    ${CMAKE_CURRENT_LIST_DIR}/photo_tilt.h
    ${CMAKE_CURRENT_LIST_DIR}/photo_ui.cpp
    ${CMAKE_CURRENT_LIST_DIR}/photo_ui.h
    ${CMAKE_CURRENT_LIST_DIR}/particles.cpp
    ${CMAKE_CURRENT_LIST_DIR}/particles.h
    ${CMAKE_CURRENT_LIST_DIR}/particles_pipelines.cpp
    ${CMAKE_CURRENT_LIST_DIR}/particles_pipelines.h
    ${CMAKE_CURRENT_LIST_DIR}/mob_float.cpp
    ${CMAKE_CURRENT_LIST_DIR}/mob_float.h
    ${CMAKE_CURRENT_LIST_DIR}/motion_ends.cpp
    ${CMAKE_CURRENT_LIST_DIR}/motion_ends.h
    ${CMAKE_CURRENT_LIST_DIR}/gravity_kick.cpp
    ${CMAKE_CURRENT_LIST_DIR}/gravity_kick.h
    ${CMAKE_CURRENT_LIST_DIR}/gravity_slide.cpp
    ${CMAKE_CURRENT_LIST_DIR}/gravity_slide.h
    ${CMAKE_CURRENT_LIST_DIR}/cloth_step.cpp
    ${CMAKE_CURRENT_LIST_DIR}/cloth_step.h
    ${CMAKE_CURRENT_LIST_DIR}/comic_camera.cpp
    ${CMAKE_CURRENT_LIST_DIR}/comic_camera.h
    ${CMAKE_CURRENT_LIST_DIR}/cord_bend.cpp
    ${CMAKE_CURRENT_LIST_DIR}/cord_bend.h
    ${CMAKE_CURRENT_LIST_DIR}/crowd_reach.cpp
    ${CMAKE_CURRENT_LIST_DIR}/crowd_reach.h
    ${CMAKE_CURRENT_LIST_DIR}/kat_steps.cpp
    ${CMAKE_CURRENT_LIST_DIR}/kat_steps.h
    ${CMAKE_CURRENT_LIST_DIR}/kick_landing.cpp
    ${CMAKE_CURRENT_LIST_DIR}/kick_landing.h
    ${CMAKE_CURRENT_LIST_DIR}/layout_clock.cpp
    ${CMAKE_CURRENT_LIST_DIR}/layout_clock.h
    ${CMAKE_CURRENT_LIST_DIR}/marker_fit.cpp
    ${CMAKE_CURRENT_LIST_DIR}/marker_fit.h
    ${CMAKE_CURRENT_LIST_DIR}/scripted_moves.cpp
    ${CMAKE_CURRENT_LIST_DIR}/scripted_moves.h
    ${CMAKE_CURRENT_LIST_DIR}/dynamic_resolution.cpp
    ${CMAKE_CURRENT_LIST_DIR}/dynamic_resolution.h
    ${CMAKE_CURRENT_LIST_DIR}/frame_generation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/frame_generation.h
    ${CMAKE_CURRENT_LIST_DIR}/face_pictures.cpp
    ${CMAKE_CURRENT_LIST_DIR}/face_pictures.h
    ${CMAKE_CURRENT_LIST_DIR}/frame_windows.cpp
    ${CMAKE_CURRENT_LIST_DIR}/frame_windows.h
    ${CMAKE_CURRENT_LIST_DIR}/hair_flutter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/hair_flutter.h
    ${CMAKE_CURRENT_LIST_DIR}/strand_step.cpp
    ${CMAKE_CURRENT_LIST_DIR}/strand_step.h
    ${CMAKE_CURRENT_LIST_DIR}/water_splashes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/water_splashes.h
    ${CMAKE_CURRENT_LIST_DIR}/slide_camera.cpp
    ${CMAKE_CURRENT_LIST_DIR}/slide_camera.h
    ${CMAKE_CURRENT_LIST_DIR}/slide_motion.cpp
    ${CMAKE_CURRENT_LIST_DIR}/slide_motion.h
    ${CMAKE_CURRENT_LIST_DIR}/smoke_and_dust.cpp
    ${CMAKE_CURRENT_LIST_DIR}/smoke_and_dust.h
    ${CMAKE_CURRENT_LIST_DIR}/smoke_effects.h
    ${CMAKE_CURRENT_LIST_DIR}/speed_streaks.cpp
    ${CMAKE_CURRENT_LIST_DIR}/speed_streaks.h
    ${CMAKE_CURRENT_LIST_DIR}/field_of_view.cpp
    ${CMAKE_CURRENT_LIST_DIR}/field_of_view.h
    ${CMAKE_CURRENT_LIST_DIR}/float_spin.cpp
    ${CMAKE_CURRENT_LIST_DIR}/float_spin.h
    ${CMAKE_CURRENT_LIST_DIR}/crow_circle.cpp
    ${CMAKE_CURRENT_LIST_DIR}/crow_circle.h
    ${CMAKE_CURRENT_LIST_DIR}/render_entries.cpp
    ${CMAKE_CURRENT_LIST_DIR}/render_entries.h
    ${CMAKE_CURRENT_LIST_DIR}/pool_chunks.cpp
    ${CMAKE_CURRENT_LIST_DIR}/pool_chunks.h
    ${CMAKE_CURRENT_LIST_DIR}/portable_image.h
    ${CMAKE_CURRENT_LIST_DIR}/view_constants.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view_constants.h
    ${CMAKE_CURRENT_LIST_DIR}/present_pacing.cpp
    ${CMAKE_CURRENT_LIST_DIR}/present_pacing.h
    ${CMAKE_CURRENT_LIST_DIR}/view_split.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view_split.h
    ${CMAKE_CURRENT_LIST_DIR}/tree_walk.cpp
    ${CMAKE_CURRENT_LIST_DIR}/tree_walk.h
    ${CMAKE_CURRENT_LIST_DIR}/turn_blends.cpp
    ${CMAKE_CURRENT_LIST_DIR}/turn_blends.h
    ${CMAKE_CURRENT_LIST_DIR}/upkeep_rate.cpp
    ${CMAKE_CURRENT_LIST_DIR}/upkeep_rate.h
    ${CMAKE_CURRENT_LIST_DIR}/pass_times.cpp
    ${CMAKE_CURRENT_LIST_DIR}/pass_times.h
    ${CMAKE_CURRENT_LIST_DIR}/path_steps.cpp
    ${CMAKE_CURRENT_LIST_DIR}/path_steps.h
    ${CMAKE_CURRENT_LIST_DIR}/pipeline.cpp
    ${CMAKE_CURRENT_LIST_DIR}/presenter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/presenter.h
    ${CMAKE_CURRENT_LIST_DIR}/player_area.cpp
    ${CMAKE_CURRENT_LIST_DIR}/player_area.h
    ${CMAKE_CURRENT_LIST_DIR}/player_control.cpp
    ${CMAKE_CURRENT_LIST_DIR}/player_control.h
    ${CMAKE_CURRENT_LIST_DIR}/pipeline.h
    ${CMAKE_CURRENT_LIST_DIR}/point_lights.cpp
    ${CMAKE_CURRENT_LIST_DIR}/point_lights.h
    ${CMAKE_CURRENT_LIST_DIR}/renderer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/renderer.h
    ${CMAKE_CURRENT_LIST_DIR}/renderer_stats.cpp
    ${CMAKE_CURRENT_LIST_DIR}/renderer_stats.h
    ${CMAKE_CURRENT_LIST_DIR}/save_slots.cpp
    ${CMAKE_CURRENT_LIST_DIR}/save_slots.h
    ${CMAKE_CURRENT_LIST_DIR}/scene.h
    ${CMAKE_CURRENT_LIST_DIR}/scene_ring.cpp
    ${CMAKE_CURRENT_LIST_DIR}/scene_ring.h
    ${CMAKE_CURRENT_LIST_DIR}/screen_shake.cpp
    ${CMAKE_CURRENT_LIST_DIR}/screen_shake.h
    ${CMAKE_CURRENT_LIST_DIR}/screenshot.cpp
    ${CMAKE_CURRENT_LIST_DIR}/screenshot.h
    ${CMAKE_CURRENT_LIST_DIR}/script_timers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/script_timers.h
    ${CMAKE_CURRENT_LIST_DIR}/self_translucent.cpp
    ${CMAKE_CURRENT_LIST_DIR}/self_translucent.h
    ${CMAKE_CURRENT_LIST_DIR}/settings.cpp
    ${CMAKE_CURRENT_LIST_DIR}/settings.h
    ${CMAKE_CURRENT_LIST_DIR}/sgsr2.cpp
    ${CMAKE_CURRENT_LIST_DIR}/sgsr2.h
    ${CMAKE_CURRENT_LIST_DIR}/effect_emitter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/effect_emitter.h
    ${CMAKE_CURRENT_LIST_DIR}/shadow_distance.cpp
    ${CMAKE_CURRENT_LIST_DIR}/shadow_distance.h
    ${CMAKE_CURRENT_LIST_DIR}/shadow_trace.cpp
    ${CMAKE_CURRENT_LIST_DIR}/shadow_trace.h
    ${CMAKE_CURRENT_LIST_DIR}/shadows.cpp
    ${CMAKE_CURRENT_LIST_DIR}/shadows.h
    ${CMAKE_CURRENT_LIST_DIR}/shape_layout.h
    ${CMAKE_CURRENT_LIST_DIR}/sound_delay.cpp
    ${CMAKE_CURRENT_LIST_DIR}/sound_delay.h
    ${CMAKE_CURRENT_LIST_DIR}/splash.cpp
    ${CMAKE_CURRENT_LIST_DIR}/splash.h
    ${CMAKE_CURRENT_LIST_DIR}/special_cameras.cpp
    ${CMAKE_CURRENT_LIST_DIR}/special_cameras.h
    ${CMAKE_CURRENT_LIST_DIR}/start_error.cpp
    ${CMAKE_CURRENT_LIST_DIR}/start_error.h
    ${CMAKE_CURRENT_LIST_DIR}/stand_ins.cpp
    ${CMAKE_CURRENT_LIST_DIR}/stand_ins.h
    ${CMAKE_CURRENT_LIST_DIR}/stick_tilt.cpp
    ${CMAKE_CURRENT_LIST_DIR}/stick_tilt.h
    ${CMAKE_CURRENT_LIST_DIR}/swapchain.cpp
    ${CMAKE_CURRENT_LIST_DIR}/swapchain.h
    ${CMAKE_CURRENT_LIST_DIR}/window_turn.h
    ${CMAKE_CURRENT_LIST_DIR}/texture_layout.cpp
    ${CMAKE_CURRENT_LIST_DIR}/texture_layout.h
    ${CMAKE_CURRENT_LIST_DIR}/textures.cpp
    ${CMAKE_CURRENT_LIST_DIR}/textures.h
    ${CMAKE_CURRENT_LIST_DIR}/timeline.cpp
    ${CMAKE_CURRENT_LIST_DIR}/timeline.h
    ${CMAKE_CURRENT_LIST_DIR}/ui.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ui.h
    ${CMAKE_CURRENT_LIST_DIR}/ui_capture.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ui_capture.h
    ${CMAKE_CURRENT_LIST_DIR}/ui_items.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ui_items.h
    ${CMAKE_CURRENT_LIST_DIR}/ui_items_elements.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ui_items_internal.h
    ${CMAKE_CURRENT_LIST_DIR}/ui_items_passes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ui_items_text.cpp
    ${CMAKE_CURRENT_LIST_DIR}/upscaler.cpp
    ${CMAKE_CURRENT_LIST_DIR}/upscaler.h
    ${CMAKE_CURRENT_LIST_DIR}/vblank.cpp
    ${CMAKE_CURRENT_LIST_DIR}/vblank.h
    ${CMAKE_CURRENT_LIST_DIR}/vegetation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/velocity.cpp
    ${CMAKE_CURRENT_LIST_DIR}/velocity.h
    ${CMAKE_CURRENT_LIST_DIR}/vegetation.h
    ${CMAKE_CURRENT_LIST_DIR}/vulkan_driver.cpp
    ${CMAKE_CURRENT_LIST_DIR}/vulkan_driver.h
    ${CMAKE_CURRENT_LIST_DIR}/window.cpp
    ${CMAKE_CURRENT_LIST_DIR}/window.h
    ${CMAKE_CURRENT_LIST_DIR}/water.cpp
    ${CMAKE_CURRENT_LIST_DIR}/water.h
    ${CMAKE_CURRENT_LIST_DIR}/world.cpp
    ${CMAKE_CURRENT_LIST_DIR}/world.h)

# The renderer's shaders: glslang makes SPIR-V, spirv-opt optimises it, as a driver's compiler can
# take minutes over glslang's own output, and its words become a header.
set(GR2PORT_SPIRV_OPT spirv-opt)
if (CMAKE_CROSSCOMPILING)
    set(GR2PORT_GLSLANG ${GR2PORT_HOST_GLSLANG})
    set(GR2PORT_SPIRV_OPT ${GR2PORT_HOST_SPIRV_OPT})
elseif (TARGET glslang-standalone)
    set(GR2PORT_GLSLANG glslang-standalone)
elseif (TARGET glslang::glslang-standalone)
    set(GR2PORT_GLSLANG glslang::glslang-standalone)
endif()
set(GR2PORT_DIR ${CMAKE_CURRENT_LIST_DIR})
set(GR2PORT_HEADER_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/shader_header.cmake)
set(GR2PORT_SHADER_INCLUDE ${CMAKE_CURRENT_BINARY_DIR}/gr2port_shaders/include)
set(GR2PORT_SHADER_DIR ${GR2PORT_SHADER_INCLUDE}/graphics/gr2port/shaders)
set(GR2PORT_SHADER_HEADERS "")
# Arguments after a shader's name go to glslang. GR2PORT_ANDROID turns on the workarounds for
# Qualcomm's own driver, which draws when Turnip does not load.
if (ANDROID)
    set(GR2PORT_SHADER_DEFINES -DGR2PORT_ANDROID)
endif()
function(gr2port_add_shader FILENAME SHADER_NAME)
    set(HEADER_FILE ${GR2PORT_SHADER_DIR}/${SHADER_NAME}.h)
    set(SPIRV_FILE ${GR2PORT_SHADER_DIR}/${SHADER_NAME}.spv)
    set(DEPFILE ${SPIRV_FILE}.d)
    string(TOUPPER ${SHADER_NAME} SYMBOL)
    add_custom_command(
        OUTPUT ${SPIRV_FILE} ${HEADER_FILE}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${GR2PORT_SHADER_DIR}
        COMMAND ${GR2PORT_GLSLANG} --target-env vulkan1.3 ${GR2PORT_SHADER_DEFINES} ${ARGN}
                -o ${SPIRV_FILE} --depfile ${DEPFILE}
                ${GR2PORT_DIR}/shaders/${FILENAME}
        COMMAND ${GR2PORT_SPIRV_OPT} -O ${SPIRV_FILE} -o ${SPIRV_FILE}
        COMMAND ${CMAKE_COMMAND} "-DSPIRV_FILE=${SPIRV_FILE}" "-DHEADER_FILE=${HEADER_FILE}"
                "-DSYMBOL=${SYMBOL}" -P ${GR2PORT_HEADER_SCRIPT}
        DEPENDS ${GR2PORT_GLSLANG} ${GR2PORT_SPIRV_OPT} ${GR2PORT_DIR}/shaders/${FILENAME}
                ${GR2PORT_HEADER_SCRIPT}
        DEPFILE ${DEPFILE}
        BYPRODUCTS ${DEPFILE}
        COMMENT "Building GR2port shader ${FILENAME}"
        VERBATIM)
    set(GR2PORT_SHADER_HEADERS ${GR2PORT_SHADER_HEADERS} ${HEADER_FILE} PARENT_SCOPE)
endfunction()
gr2port_add_shader(self_translucent.vert self_translucent_vert)
gr2port_add_shader(self_translucent.frag self_translucent_frag)
gr2port_add_shader(character.vert character_vert)
gr2port_add_shader(character.frag character_frag)
gr2port_add_shader(character_depth.frag character_depth_frag)
# The Character list's depth with its motion, for the upscalers and frame generation.
gr2port_add_shader(character.vert character_motion_vert -DCHARACTER_MOTION)
# Motion Warp's characters, which draw into its frames (FrameGeneration::BeginCharacters).
gr2port_add_shader(character.vert character_warp_vert -DCHARACTER_MOTION -DCHARACTER_WARP)
# The experimental speedups' programs (Settings::Speedups).
gr2port_add_shader(character.vert character_speedups_vert -DSPEEDUPS)
gr2port_add_shader(character.frag character_speedups_frag -DSPEEDUPS)
gr2port_add_shader(character.vert character_motion_speedups_vert -DCHARACTER_MOTION -DSPEEDUPS)
gr2port_add_shader(character.vert character_warp_speedups_vert -DCHARACTER_MOTION -DCHARACTER_WARP
                   -DSPEEDUPS)
gr2port_add_shader(character_depth.frag character_depth_motion_frag -DCHARACTER_MOTION)
gr2port_add_shader(character_depth.frag character_depth_warp_frag -DCHARACTER_MOTION
                   -DCHARACTER_WARP)
gr2port_add_shader(character_depth.frag interior_motion_frag -DCHARACTER_MOTION -DINTERIOR)
gr2port_add_shader(character_depth.frag interior_warp_frag -DCHARACTER_MOTION -DCHARACTER_WARP
                   -DINTERIOR)
gr2port_add_shader(interior.frag interior_frag)
gr2port_add_shader(lambert.vert lambert_vert)
gr2port_add_shader(lambert.vert lambert_speedups_vert -DSPEEDUPS)
gr2port_add_shader(merged_draws.comp merged_draws_comp)
gr2port_add_shader(drawn_triangles.comp drawn_triangles_comp -DSPEEDUPS)
gr2port_add_shader(drawn_places.comp drawn_places_comp)
gr2port_add_shader(drawn_indices.comp drawn_indices_comp)
gr2port_add_shader(lambert.frag lambert_frag)
gr2port_add_shader(vision.frag vision_frag)
gr2port_add_shader(bloom_depth.frag bloom_depth_frag)
gr2port_add_shader(contour.vert contour_vert)
gr2port_add_shader(contour_edges.comp contour_edges_comp)
gr2port_add_shader(contour.vert contour_speedups_vert -DSPEEDUPS)
gr2port_add_shader(contour_edges.comp contour_edges_speedups_comp -DSPEEDUPS)
gr2port_add_shader(contour.frag contour_frag)
gr2port_add_shader(contour.frag contour_carried_frag -DCARRIED)
gr2port_add_shader(fullscreen.vert fullscreen_vert)
# Over the window, whose images may be turned.
gr2port_add_shader(fullscreen.vert fullscreen_window_vert -DWINDOW)
gr2port_add_shader(sky.frag sky_frag)
gr2port_add_shader(luminance.comp luminance_comp)
gr2port_add_shader(luminance.comp luminance_subgroup_comp -DSUBGROUP)
gr2port_add_shader(light_grid.comp light_grid_comp)
gr2port_add_shader(light_grid.comp light_grid_speedups_comp -DSPEEDUPS)
gr2port_add_shader(particle_active.comp particle_active_comp)
gr2port_add_shader(particle_compact.comp particle_compact_comp)
gr2port_add_shader(particle_list.comp particle_list_comp)
gr2port_add_shader(particle_merge.comp particle_merge_comp)
gr2port_add_shader(particle_view.comp particle_view_sprites_comp)
gr2port_add_shader(particle_view.comp particle_view_models_comp -DMODELS)
gr2port_add_shader(particle_area.vert particle_area_vert)
gr2port_add_shader(particle_step.comp particle_step_comp)
gr2port_add_shader(particle_half.frag particle_half_frag)
gr2port_add_shader(particle_half.frag particle_half_merge_frag -DMERGE)
gr2port_add_shader(antialias_off.comp antialias_off_comp)
gr2port_add_shader(upscale_sharpen.comp upscale_sharpen_comp)
# FSR 1's EASU (look.cpp).
gr2port_add_shader(fsr1_easu.comp fsr1_easu_comp)
gr2port_add_shader(fsr1_easu.comp fsr1_easu_linear_comp -DLINEAR)
# The internal render size's resample to the window's size (look.cpp).
gr2port_add_shader(resample.comp resample_comp)
gr2port_add_shader(resample.comp resample_down_comp -DDOWN)
# Snapdragon Game Super Resolution 2's passes (sgsr2.cpp).
gr2port_add_shader(sgsr2_convert.frag sgsr2_convert_frag)
gr2port_add_shader(sgsr2_activate.frag sgsr2_activate_frag)
gr2port_add_shader(sgsr2_upscale.frag sgsr2_upscale_frag)
gr2port_add_shader(sgsr2_upscale.frag sgsr2_upscale_srgb_frag -DSRGB)
gr2port_add_shader(collision_backup.comp collision_backup_comp)
gr2port_add_shader(exposure.comp exposure_comp)
gr2port_add_shader(composite.frag composite_frag)
gr2port_add_shader(composite.frag composite_speedups_frag -DSPEEDUPS)
gr2port_add_shader(composite_hdr.frag composite_hdr_frag)
gr2port_add_shader(tonemap.frag tonemap_frag)
gr2port_add_shader(tonemap.frag tonemap_encode_frag -DENCODE)
gr2port_add_shader(tonemap.frag tonemap_composite_frag -DENCODE -DCOMPOSITE)
gr2port_add_shader(tonemap.frag tonemap_composite_speedups_frag -DENCODE -DCOMPOSITE -DSPEEDUPS)
gr2port_add_shader(tonemap.frag tonemap_composite_hudless_frag
                   -DENCODE -DCOMPOSITE -DSPEEDUPS -DHUDLESS)
gr2port_add_shader(antialias.comp antialias_comp)
gr2port_add_shader(bloom_extract.frag bloom_extract_frag)
gr2port_add_shader(bloom_extract.frag bloom_extract_meter_frag -DMETER)
gr2port_add_shader(bloom_extract.frag bloom_extract_list_frag -DLIST)
gr2port_add_shader(bloom_extract.frag bloom_extract_list_meter_frag -DLIST -DMETER)
gr2port_add_shader(bloom_blur.frag bloom_blur_frag)
gr2port_add_shader(bloom_blur.frag bloom_blur_list_across_frag -DLIST_ACROSS)
gr2port_add_shader(bloom_blur.frag bloom_blur_list_down_frag -DLIST_DOWN)
gr2port_add_shader(fog_bake.comp fog_bake_comp)
gr2port_add_shader(fog_darkness.comp fog_darkness_comp)
gr2port_add_shader(fog_density.comp fog_density_comp)
gr2port_add_shader(fog_density.comp fog_density_speedups_comp -DSPEEDUPS)
gr2port_add_shader(fog_shadow.comp fog_shadow_comp)
gr2port_add_shader(fog_scatter.comp fog_scatter_comp)
gr2port_add_shader(fog_scatter.comp fog_scatter_moving_comp -DMOVING)
gr2port_add_shader(fog_apply.frag fog_apply_frag)
gr2port_add_shader(fog_apply.frag fog_behind_frag -DBEHIND)
gr2port_add_shader(fog_apply.frag fog_panes_frag -DBEHIND -DPANES)
gr2port_add_shader(world.vert world_vert)
gr2port_add_shader(world.vert world_speedups_vert -DSPEEDUPS)
gr2port_add_shader(world.frag world_frag)
gr2port_add_shader(world.frag world_alpha_frag -DALPHA_TEST)
# The speedups' world pixel programs: without the lane by lane pass.
gr2port_add_shader(world.frag world_speedups_frag -DSPEEDUPS)
gr2port_add_shader(world.frag world_alpha_speedups_frag -DALPHA_TEST -DSPEEDUPS)
# For the GPU Crash Catcher: the programs with loop limits, which count the limits they reach.
gr2port_add_shader(character.frag character_catcher_frag -DCATCHER)
gr2port_add_shader(character_depth.frag character_depth_catcher_frag -DCATCHER)
gr2port_add_shader(character_depth.frag character_depth_motion_catcher_frag -DCHARACTER_MOTION
                   -DCATCHER)
gr2port_add_shader(world.frag world_catcher_frag -DCATCHER)
gr2port_add_shader(world.frag world_alpha_catcher_frag -DALPHA_TEST -DCATCHER)
gr2port_add_shader(gpu_emitter_spawn.comp gpu_emitter_spawn_catcher_comp -DCATCHER)
gr2port_add_shader(world_decal.vert world_decal_vert)
gr2port_add_shader(world_decal.vert world_decal_speedups_vert -DSPEEDUPS)
gr2port_add_shader(world_decal.frag world_decal_frag)
gr2port_add_shader(world_decal.frag world_decal_speedups_frag -DSPEEDUPS)
gr2port_add_shader(glass.vert glass_vert)
gr2port_add_shader(glass.vert glass_speedups_vert -DSPEEDUPS)
gr2port_add_shader(glass.frag glass_frag)
gr2port_add_shader(world_lines.comp world_lines_comp)
gr2port_add_shader(occlusion.comp occlusion_comp)
gr2port_add_shader(velocity.comp velocity_comp)
# Also writes the occlusion's depth levels, which read the same depths.
gr2port_add_shader(velocity.comp velocity_levels_comp -DDEPTH_LEVELS)
gr2port_add_shader(velocity.comp velocity_marks_comp -DDEPTH_LEVELS -DMARKS_ALONE)
gr2port_add_shader(world_motion.frag world_motion_frag)
gr2port_add_shader(world_motion.frag world_motion_marks_frag -DMARKS)
gr2port_add_shader(world_motion.vert world_motion_vert)
gr2port_add_shader(frame_generation_depth.comp frame_generation_depth_comp)
gr2port_add_shader(frame_generation_near.comp frame_generation_near_comp)
gr2port_add_shader(frame_generation_tiles.comp frame_generation_tiles_comp)
gr2port_add_shader(frame_generation_fronts.comp frame_generation_fronts_comp)
gr2port_add_shader(frame_generation_fronts.comp frame_generation_votes_comp -DVOTE)
gr2port_add_shader(frame_generation_warp.frag frame_generation_warp_frag)
gr2port_add_shader(frame_generation_warp.frag frame_generation_warp_world_frag -DWORLD)
gr2port_add_shader(frame_generation_glow.comp frame_generation_glow_comp)
gr2port_add_shader(frame_generation_ground.comp frame_generation_ground_comp)
gr2port_add_shader(frame_generation_ground.comp frame_generation_ground_spread_comp -DSPREAD)
gr2port_add_shader(frame_generation_marks.comp frame_generation_marks_comp)
gr2port_add_shader(frame_generation_smear.comp frame_generation_smear_comp)
gr2port_add_shader(frame_generation_behind.comp frame_generation_behind_comp)
gr2port_add_shader(occlusion_depth.comp occlusion_depth_comp)
gr2port_add_shader(deferred.frag deferred_frag)
gr2port_add_shader(deferred.frag deferred_speedups_frag -DSPEEDUPS)
gr2port_add_shader(deferred.frag deferred_usual_frag -DSPEEDUPS -DUSUAL)
gr2port_add_shader(shadow.vert shadow_vert)
gr2port_add_shader(shadow.vert shadow_alpha_vert -DALPHA_TEST)
# The shadow programs with the pass's time budget, for GPUs with a device clock.
gr2port_add_shader(shadow_budget.comp shadow_budget_comp)
gr2port_add_shader(shadow.vert shadow_budget_vert -DSHADOW_BUDGET)
gr2port_add_shader(shadow.vert shadow_alpha_budget_vert -DALPHA_TEST -DSHADOW_BUDGET)
gr2port_add_shader(shadow.vert shadow_speedups_vert -DSPEEDUPS)
gr2port_add_shader(shadow.vert shadow_alpha_speedups_vert -DALPHA_TEST -DSPEEDUPS)
gr2port_add_shader(shadow.vert shadow_budget_speedups_vert -DSHADOW_BUDGET -DSPEEDUPS)
gr2port_add_shader(shadow.vert shadow_alpha_budget_speedups_vert -DALPHA_TEST -DSHADOW_BUDGET -DSPEEDUPS)
# The speedups' shadow programs with each cascade's view-projections in the push constants.
gr2port_add_shader(shadow.vert shadow_pushed_vert -DSPEEDUPS -DPUSHED)
gr2port_add_shader(shadow.vert shadow_alpha_pushed_vert -DALPHA_TEST -DSPEEDUPS -DPUSHED)
gr2port_add_shader(shadow.vert shadow_budget_pushed_vert -DSHADOW_BUDGET -DSPEEDUPS -DPUSHED)
gr2port_add_shader(shadow.vert shadow_alpha_budget_pushed_vert -DALPHA_TEST -DSHADOW_BUDGET -DSPEEDUPS -DPUSHED)
# Those for a caster drawn on its own (MergedDraws).
gr2port_add_shader(shadow.vert shadow_own_pushed_vert -DSPEEDUPS -DPUSHED -DOWN_DRAW)
gr2port_add_shader(shadow.vert shadow_alpha_own_pushed_vert -DALPHA_TEST -DSPEEDUPS -DPUSHED -DOWN_DRAW)
gr2port_add_shader(shadow.vert shadow_budget_own_pushed_vert
                   -DSHADOW_BUDGET -DSPEEDUPS -DPUSHED -DOWN_DRAW)
gr2port_add_shader(shadow.vert shadow_alpha_budget_own_pushed_vert
                   -DALPHA_TEST -DSHADOW_BUDGET -DSPEEDUPS -DPUSHED -DOWN_DRAW)
gr2port_add_shader(shadow_alpha.frag shadow_alpha_frag)
gr2port_add_shader(leaf.vert leaf_vert)
gr2port_add_shader(leaf.frag leaf_frag)
gr2port_add_shader(leaf.vert leaf_shadow_vert -DSHADOW)
gr2port_add_shader(leaf.vert leaf_shadow_budget_vert -DSHADOW -DSHADOW_BUDGET)
gr2port_add_shader(grass.comp grass_comp)
gr2port_add_shader(grass.vert grass_vert)
gr2port_add_shader(grass.frag grass_frag)
gr2port_add_shader(branch.comp branch_comp)
gr2port_add_shader(branch.vert branch_vert)
gr2port_add_shader(branch.frag branch_frag)
gr2port_add_shader(character_glass.frag character_glass_frag)
gr2port_add_shader(character_glass.vert character_glass_vert)
gr2port_add_shader(character_glass.vert character_glass_skinned_vert -DSKINNED)
gr2port_add_shader(effect.frag effect_frag)
gr2port_add_shader(effect.frag effect_plain_frag -DEFFECT_PLAIN)
gr2port_add_shader(effect.vert effect_skinned_vert -DSKINNED)
gr2port_add_shader(effect.vert effect_unskinned_vert)
gr2port_add_shader(enemy.frag enemy_frag)
gr2port_add_shader(enemy.vert enemy_vert)
gr2port_add_shader(enemy.frag enemy_boss_frag -DENEMY_BOSS)
gr2port_add_shader(enemy.vert enemy_boss_vert -DENEMY_BOSS)
gr2port_add_shader(enemy.vert enemy_boss_skinned_vert -DENEMY_BOSS -DSKINNED)
gr2port_add_shader(enemy_core.frag enemy_core_frag)
gr2port_add_shader(enemy_core_alpha.frag enemy_core_alpha_frag)
gr2port_add_shader(enemy_core.vert enemy_core_vert)
gr2port_add_shader(enemy_core.vert enemy_core_skinned_vert -DSKINNED)
gr2port_add_shader(enemy_motion.frag enemy_motion_frag)
gr2port_add_shader(enemy_motion.frag enemy_warp_frag -DENEMY_WARP)
gr2port_add_shader(enemy_motion.vert enemy_motion_vert)
gr2port_add_shader(enemy_motion.vert enemy_warp_vert -DENEMY_WARP)
gr2port_add_shader(enemy.vert enemy_skinned_vert -DSKINNED)
gr2port_add_shader(shadow_trace.frag shadow_trace_frag)
gr2port_add_shader(motion_blur.frag motion_blur_frag)
gr2port_add_shader(motion_blur_compress.comp motion_blur_compress_comp)
gr2port_add_shader(motion_blur.vert motion_blur_vert)
gr2port_add_shader(motion_blur_tiles.vert motion_blur_tiles_vert)
gr2port_add_shader(motion_blur_copy.frag motion_blur_copy_frag)
gr2port_add_shader(motion_blur_tile.comp motion_blur_tile_comp)
gr2port_add_shader(motion_blur_neighbor.comp motion_blur_neighbor_comp)
gr2port_add_shader(water.frag water_frag)
gr2port_add_shader(water.vert water_vert)
gr2port_add_shader(gpu_emitter_spawn.comp gpu_emitter_spawn_comp)
gr2port_add_shader(gpu_object_update.comp gpu_object_update_comp)
gr2port_add_shader(gpu_particle_clear.comp gpu_particle_clear_comp)
gr2port_add_shader(gpu_particle_move.comp gpu_particle_move_comp)
gr2port_add_shader(gpu_sample_mesh.comp gpu_sample_mesh_comp)
gr2port_add_shader(gpu_sample_mesh.comp gpu_sample_skinned_mesh_comp -DSKINNED)
gr2port_add_shader(model.vert model_vert)
gr2port_add_shader(model_blur.frag model_blur_frag)
gr2port_add_shader(model_blur_soft.frag model_blur_soft_frag)
gr2port_add_shader(model_distortion.frag model_distortion_frag)
gr2port_add_shader(model_distortion_soft.frag model_distortion_soft_frag)
gr2port_add_shader(model_lit.frag model_fog_lit_frag -DPARTICLE_FOG)
gr2port_add_shader(model_lit.frag model_fog_lit_f16_frag -DPARTICLE_FOG -DF16_VALUES)
gr2port_add_shader(model_lit_soft.frag model_fog_lit_soft_frag -DPARTICLE_FOG)
gr2port_add_shader(model_lit_soft.frag model_fog_lit_soft_f16_frag -DPARTICLE_FOG -DF16_VALUES)
gr2port_add_shader(sprite_plain_soft.frag model_fog_soft_frag -DMODEL -DPARTICLE_FOG)
gr2port_add_shader(sprite_plain_soft.frag model_fog_soft_f16_frag -DMODEL -DPARTICLE_FOG
                   -DF16_VALUES)
gr2port_add_shader(model_lit.frag model_lit_frag)
gr2port_add_shader(model_lit.frag model_lit_f16_frag -DF16_VALUES)
gr2port_add_shader(model_lit_soft.frag model_lit_soft_frag)
gr2port_add_shader(model_lit_soft.frag model_lit_soft_f16_frag -DF16_VALUES)
gr2port_add_shader(sprite_plain_soft.frag model_plain_soft_frag -DMODEL
                   -DPARTICLE_COMBINER_EDGE_ROUNDED)
gr2port_add_shader(sprite_plain_soft.frag model_plain_soft_f16_frag -DMODEL
                   -DPARTICLE_COMBINER_EDGE_ROUNDED -DF16_VALUES)
gr2port_add_shader(model_shadow.vert model_shadow_vert)
gr2port_add_shader(model_shadow.vert model_shadow_budget_vert -DSHADOW_BUDGET)
gr2port_add_shader(sprite_gbuffer.frag sprite_gbuffer_frag)
gr2port_add_shader(sprite_gbuffer_soft.frag sprite_gbuffer_soft_frag)
gr2port_add_shader(sprite_gbuffer_soft.frag model_gbuffer_soft_frag -DMODEL)
gr2port_add_shader(particle_effect.frag particle_effect_frag)
gr2port_add_shader(particle_effect.vert particle_effect_vert)
gr2port_add_shader(particle_effect_shadow.frag particle_effect_shadow_frag)
gr2port_add_shader(particle_effect.vert particle_effect_shadow_vert -DSHADOW)
gr2port_add_shader(particle_effect.vert particle_effect_shadow_budget_vert -DSHADOW
                   -DSHADOW_BUDGET)
gr2port_add_shader(particle_gem.frag particle_gem_frag)
gr2port_add_shader(particle_gem.vert particle_gem_vert)
gr2port_add_shader(particle_gem_shadow.vert particle_gem_shadow_vert)
gr2port_add_shader(particle_gem_shadow.vert particle_gem_shadow_budget_vert -DSHADOW_BUDGET)
gr2port_add_shader(particle_mesh_shadow.frag particle_mesh_shadow_frag)
gr2port_add_shader(particle_surface.frag particle_surface_frag)
gr2port_add_shader(particle_surface.vert particle_surface_vert)
gr2port_add_shader(model_shadow.vert particle_surface_shadow_vert -DSURFACE)
gr2port_add_shader(model_shadow.vert particle_surface_shadow_budget_vert -DSURFACE
                   -DSHADOW_BUDGET)
gr2port_add_shader(particle_surface_color.frag particle_surface_color_frag)
gr2port_add_shader(particle_surface.vert particle_surface_color_vert -DVERTEX_COLOR)
gr2port_add_shader(particle_surface_tangent.frag particle_surface_tangent_frag)
gr2port_add_shader(particle_surface.vert particle_surface_tangent_vert -DTANGENT)
gr2port_add_shader(particle_surface_tangent_color.frag particle_surface_tangent_color_frag)
gr2port_add_shader(particle_surface.vert particle_surface_tangent_color_vert -DTANGENT
                   -DVERTEX_COLOR)
gr2port_add_shader(sprite.vert sprite_vert)
# The fog passes' sprites read their material's values once a corner.
gr2port_add_shader(sprite.vert sprite_material_vert -DPARTICLE_MATERIAL_OUTPUTS)
gr2port_add_shader(sprite_motion.frag sprite_motion_frag)
gr2port_add_shader(sprite_motion.vert sprite_motion_vert)
gr2port_add_shader(sprite_blur.frag sprite_blur_frag)
gr2port_add_shader(sprite_blur_soft.frag sprite_blur_soft_frag)
gr2port_add_shader(sprite_distortion.frag sprite_distortion_frag)
gr2port_add_shader(sprite_distortion_soft.frag sprite_distortion_soft_frag)
gr2port_add_shader(sprite_ribbon.vert sprite_ribbon_vert)
gr2port_add_shader(sprite_ribbon_shadow.vert sprite_ribbon_shadow_vert)
gr2port_add_shader(sprite_ribbon_shadow.vert sprite_ribbon_shadow_budget_vert -DSHADOW_BUDGET)
gr2port_add_shader(sprite_shadow.frag sprite_shadow_frag)
gr2port_add_shader(sprite_shadow.vert sprite_shadow_vert)
gr2port_add_shader(sprite_shadow.vert sprite_shadow_budget_vert -DSHADOW_BUDGET)
gr2port_add_shader(sprite_shadow_soft.frag sprite_shadow_soft_frag)
gr2port_add_shader(sprite_plain.frag sprite_fog_frag -DPARTICLE_FOG)
gr2port_add_shader(sprite_plain.frag sprite_fog_f16_frag -DPARTICLE_FOG -DF16_VALUES)
gr2port_add_shader(sprite_lit.frag sprite_fog_lit_frag -DPARTICLE_FOG)
gr2port_add_shader(sprite_lit.frag sprite_fog_lit_f16_frag -DPARTICLE_FOG -DF16_VALUES)
gr2port_add_shader(sprite_lit_soft.frag sprite_fog_lit_soft_frag -DPARTICLE_FOG)
gr2port_add_shader(sprite_lit_soft.frag sprite_fog_lit_soft_f16_frag -DPARTICLE_FOG -DF16_VALUES)
gr2port_add_shader(sprite_plain_soft.frag sprite_fog_soft_frag -DPARTICLE_FOG)
gr2port_add_shader(sprite_plain_soft.frag sprite_fog_soft_f16_frag -DPARTICLE_FOG -DF16_VALUES)
gr2port_add_shader(sprite_plain.frag sprite_fog_flat_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL)
gr2port_add_shader(sprite_plain.frag sprite_fog_flat_f16_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL -DF16_VALUES)
gr2port_add_shader(sprite_lit.frag sprite_fog_lit_flat_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL)
gr2port_add_shader(sprite_lit.frag sprite_fog_lit_flat_f16_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL -DF16_VALUES)
gr2port_add_shader(sprite_lit_soft.frag sprite_fog_lit_soft_flat_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL)
gr2port_add_shader(sprite_lit_soft.frag sprite_fog_lit_soft_flat_f16_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL -DF16_VALUES)
gr2port_add_shader(sprite_plain_soft.frag sprite_fog_soft_flat_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL)
gr2port_add_shader(sprite_plain_soft.frag sprite_fog_soft_flat_f16_frag -DPARTICLE_FOG
                   -DPARTICLE_FLAT_MATERIAL -DF16_VALUES)
gr2port_add_shader(sprite_lit.frag sprite_lit_frag)
gr2port_add_shader(sprite_lit.frag sprite_lit_f16_frag -DF16_VALUES)
gr2port_add_shader(sprite_lit_soft.frag sprite_lit_soft_frag)
gr2port_add_shader(sprite_lit_soft.frag sprite_lit_soft_f16_frag -DF16_VALUES)
gr2port_add_shader(sprite_plain.frag sprite_plain_frag)
gr2port_add_shader(sprite_plain.frag sprite_plain_f16_frag -DF16_VALUES)
gr2port_add_shader(sprite_plain_soft.frag sprite_plain_soft_frag)
gr2port_add_shader(sprite_plain_soft.frag sprite_plain_soft_f16_frag -DF16_VALUES)
gr2port_add_shader(color_backup.comp color_backup_comp)
gr2port_add_shader(emitter_color.comp emitter_color_comp)
gr2port_add_shader(emitter_color.comp emitter_color_probe_comp -DPROBE)
gr2port_add_shader(metaball.frag metaball_frag)
gr2port_add_shader(metaball.vert metaball_vert)
gr2port_add_shader(metaball.vert metaball_skinned_vert -DSKINNED)
gr2port_add_shader(surface_blur.frag surface_blur_frag)
gr2port_add_shader(ui_master.vert ui_master_vert)
gr2port_add_shader(ui_pass.vert ui_pass_vert)
gr2port_add_shader(ui_pass_flat.vert ui_pass_flat_vert)
gr2port_add_shader(ui_skinned.vert ui_skinned_vert)
gr2port_add_shader(ui_skinned_b.vert ui_skinned_b_vert)
gr2port_add_shader(ui_transform.vert ui_transform_vert)
gr2port_add_shader(ui_transform_b.vert ui_transform_b_vert)
gr2port_add_shader(ui_stroke.vert ui_stroke_vert)
gr2port_add_shader(ui_blur.frag ui_blur_frag)
gr2port_add_shader(ui_blur_history.frag ui_blur_history_frag)
gr2port_add_shader(ui_color.frag ui_color_frag)
gr2port_add_shader(ui_color_control.frag ui_color_control_frag)
gr2port_add_shader(ui_photo.frag ui_photo_frag)
gr2port_add_shader(ui_photo.vert ui_photo_vert)
gr2port_add_shader(ui_copy.frag ui_copy_frag)
gr2port_add_shader(ui_frame.frag ui_frame_frag)
gr2port_add_shader(ui_gamma.frag ui_gamma_frag)
gr2port_add_shader(ui_mask.frag ui_mask_frag)
gr2port_add_shader(ui_mask_sprite.frag ui_mask_sprite_frag)
gr2port_add_shader(ui_masked.frag ui_masked_frag)
gr2port_add_shader(ui_movie.frag ui_movie_frag)
gr2port_add_shader(ui_sprite.frag ui_sprite_frag)
gr2port_add_shader(ui_sprite_matrix.frag ui_sprite_matrix_frag)
gr2port_add_shader(ui_stroke.frag ui_stroke_frag)
gr2port_add_shader(ui_threshold.frag ui_threshold_frag)
# The experimental speedups' UI pixel programs (Settings::Speedups).
gr2port_add_shader(ui_blur.frag ui_blur_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_blur_history.frag ui_blur_history_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_color.frag ui_color_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_color_control.frag ui_color_control_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_copy.frag ui_copy_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_frame.frag ui_frame_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_gamma.frag ui_gamma_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_mask.frag ui_mask_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_mask_sprite.frag ui_mask_sprite_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_masked.frag ui_masked_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_movie.frag ui_movie_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_photo.frag ui_photo_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_sprite.frag ui_sprite_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_sprite.frag ui_sprite_adds_speedups_frag -DSPEEDUPS -DADDS)
gr2port_add_shader(ui_sprite_matrix.frag ui_sprite_matrix_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_stroke.frag ui_stroke_speedups_frag -DSPEEDUPS)
gr2port_add_shader(ui_threshold.frag ui_threshold_speedups_frag -DSPEEDUPS)
# The vertex programs that draw a run of several draws as one (Scene::MergesUiDraws).
gr2port_add_shader(ui_skinned.vert ui_skinned_merged_vert -DMERGED)
gr2port_add_shader(ui_skinned_b.vert ui_skinned_b_merged_vert -DMERGED)
gr2port_add_shader(ui_transform.vert ui_transform_merged_vert -DMERGED)
gr2port_add_shader(ui_transform_b.vert ui_transform_b_merged_vert -DMERGED)
gr2port_add_shader(ui_skinned.vert ui_skinned_merged_text_vert -DMERGED -DTEXT_STAGE)
gr2port_add_shader(ui_skinned_b.vert ui_skinned_b_merged_text_vert -DMERGED -DTEXT_STAGE)
gr2port_add_shader(ui_transform.vert ui_transform_merged_text_vert -DMERGED -DTEXT_STAGE)
gr2port_add_shader(ui_transform_b.vert ui_transform_b_merged_text_vert -DMERGED -DTEXT_STAGE)
gr2port_add_shader(ui_present.frag ui_present_frag)
gr2port_add_shader(ui_present_hdr.frag ui_present_hdr_frag)
gr2port_add_shader(ui_present_world.frag ui_present_world_frag)
# The UI's vertex programs that fit text, for an aspect other than 16:9.
gr2port_add_shader(ui_master.vert ui_master_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_pass.vert ui_pass_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_pass_flat.vert ui_pass_flat_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_photo.vert ui_photo_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_skinned.vert ui_skinned_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_skinned_b.vert ui_skinned_b_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_transform.vert ui_transform_text_vert -DTEXT_STAGE)
gr2port_add_shader(ui_transform_b.vert ui_transform_b_text_vert -DTEXT_STAGE)
gr2port_add_shader(imgui_relay.vert imgui_relay_vert)
gr2port_add_shader(imgui_relay.frag imgui_relay_frag)
gr2port_add_shader(imgui_relay_hdr.frag imgui_relay_hdr_frag)
gr2port_add_shader(skin.comp skin_comp)
gr2port_add_shader(blend.comp blend_comp -DSPEEDUPS)
gr2port_add_shader(effector.comp effector_comp)
gr2port_add_shader(soft_body.comp soft_body_comp)
gr2port_add_shader(soft_body_write.comp soft_body_write_comp)
add_custom_target(gr2port_shaders DEPENDS ${GR2PORT_SHADER_HEADERS})
target_include_directories(gr2port PRIVATE ${GR2PORT_SHADER_INCLUDE})
add_dependencies(gr2port gr2port_shaders)
