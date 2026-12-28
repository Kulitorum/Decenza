advanced_shot {{exit_if {1} flow {3.1} volume {40} max_flow_or_pressure_range {0.3} transition {smooth} popup {Swirl 0} exit_flow_under {0.4} temperature {93} weight {1.1} name {My step 0} pressure {2.1} sensor {water} pump {flow} exit_type {flow_under} exit_flow_over {4.1} exit_pressure_over {5.1} max_flow_or_pressure {6.1} exit_pressure_under {0.3} seconds {2.50}} {exit_if {1} flow {3.2} volume {41} max_flow_or_pressure_range {0.4} transition {smooth} popup {Swirl 1} exit_flow_under {0.5} temperature {93} weight {1.2} name {My step 1} pressure {2.2} pump {flow} sensor {water} exit_type {pressure_over} exit_flow_over {4.2} exit_pressure_over {5.2} max_flow_or_pressure {6.2} seconds {17} exit_pressure_under {0.4}} {exit_if {1} flow {3.3} volume {42} max_flow_or_pressure_range {0.5} transition {smooth} popup {Swirl 2} exit_flow_under {0.6} temperature {93} weight {1.3} name {My step 2} pressure {2.3} pump {pressure} sensor {water} exit_type {flow_under} exit_flow_over {4.3} max_flow_or_pressure {6.3} exit_pressure_over {5.3} seconds {60.0} exit_pressure_under {0.5}} {exit_if {1} flow {3.4} volume {43} max_flow_or_pressure_range {0.2} transition {smooth} popup {Swirl 3} exit_flow_under {0.7} temperature {95} weight {1.4} name {My step 3} pressure {2.4} pump {flow} sensor {water} exit_type {flow_over} exit_flow_over {4.4} exit_pressure_over {5.4} max_flow_or_pressure {6.4} seconds {0} exit_pressure_under {0.6}} {exit_if {0} flow {3.5} volume {44} max_flow_or_pressure_range {0.7} transition {smooth} popup {Swirl 4} exit_flow_under {0.8} temperature {95} weight {1.5} name {My step 4} pressure {2.5} pump {pressure} sensor {water} exit_type {flow_under} exit_flow_over {4.5} exit_pressure_over {5.5} max_flow_or_pressure {6.5} seconds {0} exit_pressure_under {0.7}} {exit_if {1} flow {3.6} volume {45} max_flow_or_pressure_range {0.3} transition {fast} popup {Swirl 5} exit_flow_under {0.9} temperature {93} weight {1.6} name {My step 5} pressure {2.6} sensor {water} pump {pressure} exit_type {flow_over} exit_flow_over {4.6} max_flow_or_pressure {6.6} exit_pressure_over {5.6} exit_pressure_under {0.8} seconds {10}} {exit_if {0} flow {3.7} volume {46} max_flow_or_pressure_range {0.4} transition {fast} popup {Swirl 6} exit_flow_under {1.0} temperature {93} weight {1.7} name {My step 6} pressure {2.7} pump {pressure} sensor {water} exit_type {flow_under} exit_flow_over {4.7} max_flow_or_pressure {6.7} exit_pressure_over {5.7} seconds {0} exit_pressure_under {0.9}} {exit_if {1} flow {3.8} volume {47} max_flow_or_pressure_range {0.5} transition {smooth} popup {Swirl 7} exit_flow_under {1.1} temperature {93} weight {1.8} name {My step 7} pressure {2.8} sensor {water} pump {flow} exit_type {flow_under} exit_flow_over {4.8} max_flow_or_pressure {6.8} exit_pressure_over {5.8} exit_pressure_under {1.0} seconds {0}} {exit_if {1} flow {3.9} volume {48} max_flow_or_pressure_range {0.8} transition {fast} popup {Swirl 8} exit_flow_under {1.2} temperature {93} weight {1.9} name {My step 8} pressure {2.9} pump {flow} sensor {water} exit_type {flow_under} exit_flow_over {4.9} max_flow_or_pressure {6.9} exit_pressure_over {5.9} seconds {55} exit_pressure_under {1.1}}}
author Janek
beverage_type espresso
espresso_decline_time 30
espresso_hold_time 15
espresso_pressure 6.0
espresso_temperature 95.0
espresso_temperature_0 95.0
espresso_temperature_1 95.0
espresso_temperature_2 95.0
espresso_temperature_3 95.0
espresso_temperature_steps_enabled 0
final_desired_shot_volume 100
final_desired_shot_volume_advanced 100
final_desired_shot_volume_advanced_count_start 2
final_desired_shot_weight 36.0
final_desired_shot_weight_advanced 42.0
flow_profile_decline 1.2
flow_profile_decline_time 17
flow_profile_hold 2.0
flow_profile_hold_time 8
flow_profile_minimum_pressure 4
flow_profile_preinfusion 4
flow_profile_preinfusion_time 5
maximum_flow 0
maximum_flow_range_advanced 0.6
maximum_flow_range_default 1.0
maximum_pressure 0
maximum_pressure_range_advanced 0.6
maximum_pressure_range_default 0.9
preinfusion_flow_rate 4.0
preinfusion_stop_pressure 4.0
preinfusion_time 20
pressure_end 4.0
profile_editor A_Flow
profile_hide 1
profile_language en
profile_notes {A-Flow: an alternative profile for D-Flow}
profile_title {A-Flow / custom}
read_only 0
read_only_backup {}
settings_profile_type settings_2c
tank_desired_water_temperature 0

