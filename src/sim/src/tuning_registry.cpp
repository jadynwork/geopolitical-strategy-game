#include "gsg/sim/tuning.hpp"

#include "gsg/sim/rules.hpp"

#include "gsg/sim/assessment.hpp"
#include "gsg/sim/diplomacy.hpp"
#include "gsg/sim/external.hpp"
#include "gsg/sim/forces.hpp"
#include "gsg/sim/industry.hpp"
#include "gsg/sim/inertia.hpp"
#include "gsg/sim/laws.hpp"
#include "gsg/sim/macro.hpp"
#include "gsg/sim/war_support.hpp"
#include "gsg/sim/world_state.hpp"

#include <charconv>
#include <cmath>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gsg {

namespace {

struct Slot {
  std::string_view name;
  double* value;
};

// Every runtime tuning constant (`static inline double` in a *Params
// struct). tests/test_rules.cpp fails, naming it, when one is missing here.
// Constants still used in constant expressions stay `static constexpr` and
// are not listed.
std::vector<TuningEntry> build() {
  const Slot slots[] = {
      {"AssessmentParams.k_gravity_economy", &AssessmentParams::k_gravity_economy},
      {"AssessmentParams.k_gravity_legitimacy", &AssessmentParams::k_gravity_legitimacy},
      {"AssessmentParams.k_gravity_military", &AssessmentParams::k_gravity_military},
      {"AssessmentParams.k_gravity_slow_days", &AssessmentParams::k_gravity_slow_days},
      {"AssessmentParams.k_dependency", &AssessmentParams::k_dependency},
      {"AssessmentParams.k_security", &AssessmentParams::k_security},
      {"AssessmentParams.k_trust", &AssessmentParams::k_trust},
      {"AssessmentParams.k_threat", &AssessmentParams::k_threat},
      {"AssessmentParams.k_stance_max", &AssessmentParams::k_stance_max},
      {"AssessmentParams.k_trade_pact", &AssessmentParams::k_trade_pact},
      {"AssessmentParams.k_stance_deadband", &AssessmentParams::k_stance_deadband},
      {"AssessmentParams.k_indispensable_dependency", &AssessmentParams::k_indispensable_dependency},
      {"AssessmentParams.k_far_projection", &AssessmentParams::k_far_projection},
      {"AssessmentParams.k_security_unprojected", &AssessmentParams::k_security_unprojected},
      {"AssessmentParams.k_security_allied", &AssessmentParams::k_security_allied},
      {"AssessmentParams.k_rising_gravity", &AssessmentParams::k_rising_gravity},
      {"AssessmentParams.k_rising_military", &AssessmentParams::k_rising_military},
      {"AssessmentParams.k_rising_full", &AssessmentParams::k_rising_full},
      {"AssessmentParams.k_allied_projection", &AssessmentParams::k_allied_projection},
      {"DiplomacyParams.k_aid_gdp_share", &DiplomacyParams::k_aid_gdp_share},
      {"DiplomacyParams.k_aid_min", &DiplomacyParams::k_aid_min},
      {"DiplomacyParams.k_aid_relation_per_gdp_share", &DiplomacyParams::k_aid_relation_per_gdp_share},
      {"DiplomacyParams.k_aid_relation_cap", &DiplomacyParams::k_aid_relation_cap},
      {"DiplomacyParams.k_deal_max_days", &DiplomacyParams::k_deal_max_days},
      {"DiplomacyParams.k_deal_seller_keep_days", &DiplomacyParams::k_deal_seller_keep_days},
      {"DiplomacyParams.k_deal_buyer_target_days", &DiplomacyParams::k_deal_buyer_target_days},
      {"DiplomacyParams.k_deal_min_days", &DiplomacyParams::k_deal_min_days},
      {"DiplomacyParams.k_food_gdp_share", &DiplomacyParams::k_food_gdp_share},
      {"DiplomacyParams.k_energy_gdp_share", &DiplomacyParams::k_energy_gdp_share},
      {"DiplomacyParams.k_materials_gdp_share", &DiplomacyParams::k_materials_gdp_share},
      {"DiplomacyParams.k_deal_pact_discount", &DiplomacyParams::k_deal_pact_discount},
      {"DiplomacyParams.k_deal_relation_bonus", &DiplomacyParams::k_deal_relation_bonus},
      {"ExternalParams.k_export_price_elasticity", &ExternalParams::k_export_price_elasticity},
      {"ExternalParams.k_import_price_elasticity", &ExternalParams::k_import_price_elasticity},
      {"ExternalParams.k_export_income_elasticity", &ExternalParams::k_export_income_elasticity},
      {"ExternalParams.k_import_income_elasticity", &ExternalParams::k_import_income_elasticity},
      {"ExternalParams.k_max_marginal_import", &ExternalParams::k_max_marginal_import},
      {"ExternalParams.k_max_basket_import_share", &ExternalParams::k_max_basket_import_share},
      {"ExternalParams.k_fx_real_rate", &ExternalParams::k_fx_real_rate},
      {"ExternalParams.k_fx_real_rate_gap_cap", &ExternalParams::k_fx_real_rate_gap_cap},
      {"ExternalParams.k_fx_risk_premium", &ExternalParams::k_fx_risk_premium},
      {"ExternalParams.k_fx_current_account", &ExternalParams::k_fx_current_account},
      {"ExternalParams.k_fx_reserve_stress", &ExternalParams::k_fx_reserve_stress},
      {"ExternalParams.k_fx_ppp_reversion", &ExternalParams::k_fx_ppp_reversion},
      {"ExternalParams.k_import_pass_through", &ExternalParams::k_import_pass_through},
      {"ExternalParams.k_import_inflation_cap", &ExternalParams::k_import_inflation_cap},
      {"ExternalParams.k_adequate_import_months", &ExternalParams::k_adequate_import_months},
      {"ExternalParams.k_world_inflation", &ExternalParams::k_world_inflation},
      {"ExternalParams.k_q_bound", &ExternalParams::k_q_bound},
      {"ExternalParams.k_min_import_share", &ExternalParams::k_min_import_share},
      {"ExternalParams.k_days_per_year", &ExternalParams::k_days_per_year},
      {"ForcesParams.k_usd_per_capita_neutral", &ForcesParams::k_usd_per_capita_neutral},
      {"ForcesParams.k_disband_strength", &ForcesParams::k_disband_strength},
      {"ForcesParams.k_capture_unrest", &ForcesParams::k_capture_unrest},
      {"ForcesParams.k_secure_unrest_relief", &ForcesParams::k_secure_unrest_relief},
      {"ForcesParams.k_rebel_win_unrest", &ForcesParams::k_rebel_win_unrest},
      {"ForcesParams.k_default_experience_gain", &ForcesParams::k_default_experience_gain},
      {"ForcesParams.k_wound_return_per_day", &ForcesParams::k_wound_return_per_day},
      {"ForcesParams.k_wound_invalided_per_day", &ForcesParams::k_wound_invalided_per_day},
      {"ForcesParams.k_squad_heal_per_day", &ForcesParams::k_squad_heal_per_day},
      {"ForcesParams.k_battle_infrastructure_damage", &ForcesParams::k_battle_infrastructure_damage},
      {"ForcesParams.k_battle_site_damage_threshold", &ForcesParams::k_battle_site_damage_threshold},
      {"ForcesParams.k_materials_per_vehicle", &ForcesParams::k_materials_per_vehicle},
      {"ForcesParams.k_strength_per_soldier", &ForcesParams::k_strength_per_soldier},
      {"ForcesParams.k_morale_recovery", &ForcesParams::k_morale_recovery},
      {"ForcesParams.k_rest_morale", &ForcesParams::k_rest_morale},
      {"ForcesParams.k_garrison_troops", &ForcesParams::k_garrison_troops},
      {"ForcesParams.k_ai_strength_per_company", &ForcesParams::k_ai_strength_per_company},
      {"ForcesParams.k_ai_war_chance_ally", &ForcesParams::k_ai_war_chance_ally},
      {"ForcesParams.k_ai_war_chance_reclaim", &ForcesParams::k_ai_war_chance_reclaim},
      {"ForcesParams.k_ai_war_chance_border", &ForcesParams::k_ai_war_chance_border},
      {"ForcesParams.k_ai_war_chance_opportunism", &ForcesParams::k_ai_war_chance_opportunism},
      {"ForcesParams.k_ai_war_turmoil_approval", &ForcesParams::k_ai_war_turmoil_approval},
      {"ForcesParams.k_ai_war_strength_ratio", &ForcesParams::k_ai_war_strength_ratio},
      {"ForcesParams.k_grievance_step", &ForcesParams::k_grievance_step},
      {"ForcesParams.k_grievance_relief", &ForcesParams::k_grievance_relief},
      {"ForcesParams.k_grievance_max", &ForcesParams::k_grievance_max},
      {"ForcesParams.k_crisis_threshold", &ForcesParams::k_crisis_threshold},
      {"ForcesParams.k_crisis_war_chance", &ForcesParams::k_crisis_war_chance},
      {"ForcesParams.k_crisis_war_chance_reclaim", &ForcesParams::k_crisis_war_chance_reclaim},
      {"ForcesParams.k_exhaustion_casualties", &ForcesParams::k_exhaustion_casualties},
      {"ForcesParams.k_exhaustion_damage", &ForcesParams::k_exhaustion_damage},
      {"ForcesParams.k_exhaustion_materials", &ForcesParams::k_exhaustion_materials},
      {"ForcesParams.k_exhaustion_per_war_day", &ForcesParams::k_exhaustion_per_war_day},
      {"ForcesParams.k_exhaustion_decisive", &ForcesParams::k_exhaustion_decisive},
      {"ForcesParams.k_peace_exhaustion", &ForcesParams::k_peace_exhaustion},
      {"ForcesParams.k_peace_winning_ratio", &ForcesParams::k_peace_winning_ratio},
      {"ForcesParams.k_universal_healthcare_heal", &ForcesParams::k_universal_healthcare_heal},
      {"ForcesParams.k_war_damage_per_battle", &ForcesParams::k_war_damage_per_battle},
      {"ForcesParams.k_war_damage_output", &ForcesParams::k_war_damage_output},
      {"ForcesParams.k_repair_per_day", &ForcesParams::k_repair_per_day},
      {"ForcesParams.k_repair_materials", &ForcesParams::k_repair_materials},
      {"ForcesParams.k_collateral_unrest", &ForcesParams::k_collateral_unrest},
      {"ForcesParams.k_armour_energy_floor", &ForcesParams::k_armour_energy_floor},
      {"ForcesParams.k_supply_reach_km", &ForcesParams::k_supply_reach_km},
      {"ForcesParams.k_depot_reach_km", &ForcesParams::k_depot_reach_km},
      {"ForcesParams.k_supply_fade_km", &ForcesParams::k_supply_fade_km},
      {"ForcesParams.k_depot_cost_musd", &ForcesParams::k_depot_cost_musd},
      {"ForcesParams.k_depot_upkeep_musd_year", &ForcesParams::k_depot_upkeep_musd_year},
      {"ForcesParams.k_ai_depot_supply", &ForcesParams::k_ai_depot_supply},
      {"ForcesParams.k_refit_supply", &ForcesParams::k_refit_supply},
      {"ForcesParams.k_supply_morale", &ForcesParams::k_supply_morale},
      {"ForcesParams.k_attrition_supply", &ForcesParams::k_attrition_supply},
      {"ForcesParams.k_supply_attrition_per_day", &ForcesParams::k_supply_attrition_per_day},
      {"ForcesParams.k_food_per_soldier_day", &ForcesParams::k_food_per_soldier_day},
      {"ForcesParams.k_fuel_per_vehicle_march", &ForcesParams::k_fuel_per_vehicle_march},
      {"ForcesParams.k_fuel_per_vehicle_combat", &ForcesParams::k_fuel_per_vehicle_combat},
      {"ForcesParams.k_ammo_per_soldier_battle", &ForcesParams::k_ammo_per_soldier_battle},
      {"ForcesParams.k_ammo_per_battery_battle", &ForcesParams::k_ammo_per_battery_battle},
      {"ForcesParams.k_army_short_coverage", &ForcesParams::k_army_short_coverage},
      {"ForcesParams.k_ammo_floor", &ForcesParams::k_ammo_floor},
      {"IndustryParams.k_immediate_diversion", &IndustryParams::k_immediate_diversion},
      {"IndustryParams.k_adaptation_rate", &IndustryParams::k_adaptation_rate},
      {"IndustryParams.k_scarcity_inflation", &IndustryParams::k_scarcity_inflation},
      {"IndustryParams.k_days_per_year", &IndustryParams::k_days_per_year},
      {"InertiaParams.k_lag_economy_days", &InertiaParams::k_lag_economy_days},
      {"InertiaParams.k_lag_legitimacy_days", &InertiaParams::k_lag_legitimacy_days},
      {"InertiaParams.k_lag_military_days", &InertiaParams::k_lag_military_days},
      {"InertiaParams.k_lag_mass_base", &InertiaParams::k_lag_mass_base},
      {"InertiaParams.k_lag_mass_slope", &InertiaParams::k_lag_mass_slope},
      {"InertiaParams.k_mass_gdp_floor_usd", &InertiaParams::k_mass_gdp_floor_usd},
      {"InertiaParams.k_mass_log_span", &InertiaParams::k_mass_log_span},
      {"InertiaParams.k_mass_default", &InertiaParams::k_mass_default},
      {"InertiaParams.k_gain_industrial_depth", &InertiaParams::k_gain_industrial_depth},
      {"InertiaParams.k_gain_trust", &InertiaParams::k_gain_trust},
      {"InertiaParams.k_gain_doctrine", &InertiaParams::k_gain_doctrine},
      {"InertiaParams.k_decay_industrial_depth", &InertiaParams::k_decay_industrial_depth},
      {"InertiaParams.k_decay_trust", &InertiaParams::k_decay_trust},
      {"InertiaParams.k_decay_doctrine", &InertiaParams::k_decay_doctrine},
      {"InertiaParams.k_decay_war_exhaustion", &InertiaParams::k_decay_war_exhaustion},
      {"InertiaParams.k_exhaustion_approval", &InertiaParams::k_exhaustion_approval},
      {"InertiaParams.k_capacity_base", &InertiaParams::k_capacity_base},
      {"InertiaParams.k_capacity_mass_slope", &InertiaParams::k_capacity_mass_slope},
      {"InertiaParams.k_capacity_trust_base", &InertiaParams::k_capacity_trust_base},
      {"InertiaParams.k_capacity_trust_slope", &InertiaParams::k_capacity_trust_slope},
      {"InertiaParams.k_friction_mass", &InertiaParams::k_friction_mass},
      {"InertiaParams.k_capital_overload", &InertiaParams::k_capital_overload},
      {"InertiaParams.k_overload_decay", &InertiaParams::k_overload_decay},
      {"InertiaParams.k_flow_deviation", &InertiaParams::k_flow_deviation},
      {"InertiaParams.k_agility_base", &InertiaParams::k_agility_base},
      {"InertiaParams.k_agility_slope", &InertiaParams::k_agility_slope},
      {"InertiaParams.k_recovery_trust_base", &InertiaParams::k_recovery_trust_base},
      {"InertiaParams.k_recovery_trust_slope", &InertiaParams::k_recovery_trust_slope},
      {"InertiaParams.k_trusted_safe_ratio", &InertiaParams::k_trusted_safe_ratio},
      {"InertiaParams.k_trusted_slope_factor", &InertiaParams::k_trusted_slope_factor},
      {"InertiaParams.k_resistant_diversion", &InertiaParams::k_resistant_diversion},
      {"InertiaParams.k_resistant_adaptation", &InertiaParams::k_resistant_adaptation},
      {"InertiaParams.k_veteran_floor_1", &InertiaParams::k_veteran_floor_1},
      {"InertiaParams.k_veteran_floor_2", &InertiaParams::k_veteran_floor_2},
      {"InertiaParams.k_readiness_doctrine", &InertiaParams::k_readiness_doctrine},
      {"InertiaParams.k_deterrent_ratio", &InertiaParams::k_deterrent_ratio},
      {"InertiaParams.k_default_doctrine", &InertiaParams::k_default_doctrine},
      {"InertiaParams.k_target_slope", &InertiaParams::k_target_slope},
      {"InertiaParams.k_target_slope_down", &InertiaParams::k_target_slope_down},
      {"InertiaParams.k_rate_up_industrial_depth", &InertiaParams::k_rate_up_industrial_depth},
      {"InertiaParams.k_rate_up_trust", &InertiaParams::k_rate_up_trust},
      {"InertiaParams.k_rate_up_doctrine", &InertiaParams::k_rate_up_doctrine},
      {"InertiaParams.k_rate_down", &InertiaParams::k_rate_down},
      {"InertiaParams.k_level_industrial_depth", &InertiaParams::k_level_industrial_depth},
      {"InertiaParams.k_level_trust", &InertiaParams::k_level_trust},
      {"InertiaParams.k_seed_capital_formation_share", &InertiaParams::k_seed_capital_formation_share},
      {"InertiaParams.k_seed_depth_divisor", &InertiaParams::k_seed_depth_divisor},
      {"InertiaParams.k_seed_depth_default", &InertiaParams::k_seed_depth_default},
      {"InertiaParams.k_seed_stock_min", &InertiaParams::k_seed_stock_min},
      {"InertiaParams.k_seed_stock_max", &InertiaParams::k_seed_stock_max},
      {"LawParams.k_starting_capital", &LawParams::k_starting_capital},
      {"LawParams.k_capital_cap", &LawParams::k_capital_cap},
      {"LawParams.k_capital_regen", &LawParams::k_capital_regen},
      {"LawParams.k_repeal_cost_share", &LawParams::k_repeal_cost_share},
      {"LawParams.k_cooldown_days", &LawParams::k_cooldown_days},
      {"LawParams.k_change_unrest", &LawParams::k_change_unrest},
      {"LawParams.k_early_repeal_trust", &LawParams::k_early_repeal_trust},
      {"LawParams.k_fiscal_rule_premium", &LawParams::k_fiscal_rule_premium},
      {"LawParams.k_reserves_diversion", &LawParams::k_reserves_diversion},
      {"LawParams.k_professional_upkeep", &LawParams::k_professional_upkeep},
      {"LawParams.k_conscription_ceiling", &LawParams::k_conscription_ceiling},
      {"LawParams.k_forward_basing_projection", &LawParams::k_forward_basing_projection},
      {"LawParams.k_ai_law_reserve", &LawParams::k_ai_law_reserve},
      {"LawParams.k_ai_law_shock", &LawParams::k_ai_law_shock},
      {"LawParams.k_ai_law_shock_over", &LawParams::k_ai_law_shock_over},
      {"LawParams.k_ai_law_premium_ok", &LawParams::k_ai_law_premium_ok},
      {"LawParams.k_ai_law_premium_bad", &LawParams::k_ai_law_premium_bad},
      {"LawParams.k_ai_law_min_approval", &LawParams::k_ai_law_min_approval},
      {"MacroParams.k_capital_share", &MacroParams::k_capital_share},
      {"MacroParams.k_depreciation", &MacroParams::k_depreciation},
      {"MacroParams.k_capital_output_ratio", &MacroParams::k_capital_output_ratio},
      {"MacroParams.k_private_investment_share", &MacroParams::k_private_investment_share},
      {"MacroParams.k_public_investment_share", &MacroParams::k_public_investment_share},
      {"MacroParams.k_tfp_research_growth", &MacroParams::k_tfp_research_growth},
      {"MacroParams.k_okun", &MacroParams::k_okun},
      {"MacroParams.k_phillips_slope", &MacroParams::k_phillips_slope},
      {"MacroParams.k_expectation_adaptive", &MacroParams::k_expectation_adaptive},
      {"MacroParams.k_expectation_anchor", &MacroParams::k_expectation_anchor},
      {"MacroParams.k_inflation_target", &MacroParams::k_inflation_target},
      {"MacroParams.k_neutral_real_rate", &MacroParams::k_neutral_real_rate},
      {"MacroParams.k_taylor_inflation", &MacroParams::k_taylor_inflation},
      {"MacroParams.k_taylor_gap", &MacroParams::k_taylor_gap},
      {"MacroParams.k_safe_debt_ratio", &MacroParams::k_safe_debt_ratio},
      {"MacroParams.k_risk_premium_slope", &MacroParams::k_risk_premium_slope},
      {"MacroParams.k_risk_premium_cap", &MacroParams::k_risk_premium_cap},
      {"MacroParams.k_rate_demand_effect", &MacroParams::k_rate_demand_effect},
      {"MacroParams.k_gap_closing", &MacroParams::k_gap_closing},
      {"MacroParams.k_level_infrastructure", &MacroParams::k_level_infrastructure},
      {"MacroParams.k_level_education", &MacroParams::k_level_education},
      {"MacroParams.k_level_healthcare", &MacroParams::k_level_healthcare},
      {"MacroParams.k_level_corruption", &MacroParams::k_level_corruption},
      {"MacroParams.k_level_crime", &MacroParams::k_level_crime},
      {"MacroParams.k_level_unrest", &MacroParams::k_level_unrest},
      {"MacroParams.k_level_unrest_disruption", &MacroParams::k_level_unrest_disruption},
      {"MacroParams.k_level_unrest_threshold", &MacroParams::k_level_unrest_threshold},
      {"MacroParams.k_level_inflation", &MacroParams::k_level_inflation},
      {"MacroParams.k_level_tax", &MacroParams::k_level_tax},
      {"MacroParams.k_default_tax_revenue_share", &MacroParams::k_default_tax_revenue_share},
      {"MacroParams.k_starting_cash_share", &MacroParams::k_starting_cash_share},
      {"MacroParams.k_days_per_year", &MacroParams::k_days_per_year},
      {"MacroParams.k_fiscal_response", &MacroParams::k_fiscal_response},
      {"MacroParams.k_fiscal_step", &MacroParams::k_fiscal_step},
      {"WarSupportParams.k_base", &WarSupportParams::k_base},
      {"WarSupportParams.k_trust", &WarSupportParams::k_trust},
      {"WarSupportParams.k_rally", &WarSupportParams::k_rally},
      {"WarSupportParams.k_exhaustion", &WarSupportParams::k_exhaustion},
      {"WarSupportParams.k_low", &WarSupportParams::k_low},
      {"WarSupportParams.k_unrest_per_day", &WarSupportParams::k_unrest_per_day},
      {"WarSupportParams.k_peace", &WarSupportParams::k_peace},
      {"EconomyParams.k_placeholder_initial_treasury", &EconomyParams::k_placeholder_initial_treasury},
      {"EconomyParams.k_placeholder_region_production", &EconomyParams::k_placeholder_region_production},
      {"EconomyParams.k_placeholder_upkeep_per_region", &EconomyParams::k_placeholder_upkeep_per_region},
      {"EconomyParams.k_placeholder_broke_unrest_raise", &EconomyParams::k_placeholder_broke_unrest_raise},
      {"EconomyParams.k_placeholder_stable_unrest_recover", &EconomyParams::k_placeholder_stable_unrest_recover},
      {"EconomyParams.k_unrest_recover_rate", &EconomyParams::k_unrest_recover_rate},
      {"EconomyParams.k_debt_unrest_rate", &EconomyParams::k_debt_unrest_rate},
      {"EconomyParams.k_debt_unrest_cap", &EconomyParams::k_debt_unrest_cap},
      {"EconomyParams.k_default_spending_level", &EconomyParams::k_default_spending_level},
      {"EconomyParams.k_placeholder_public_spend_per_region", &EconomyParams::k_placeholder_public_spend_per_region},
      {"EconomyParams.k_placeholder_spend_unrest_relief", &EconomyParams::k_placeholder_spend_unrest_relief},
      {"EconomyParams.k_default_tax_rate", &EconomyParams::k_default_tax_rate},
      {"EconomyParams.k_placeholder_tax_unrest_pressure", &EconomyParams::k_placeholder_tax_unrest_pressure},
      {"EconomyParams.k_harsh_policy_unrest", &EconomyParams::k_harsh_policy_unrest},
      {"EconomyParams.k_harsh_tax_rate", &EconomyParams::k_harsh_tax_rate},
      {"EconomyParams.k_harsh_spending_level", &EconomyParams::k_harsh_spending_level},
      {"EconomyParams.k_revenue_income_share", &EconomyParams::k_revenue_income_share},
      {"EconomyParams.k_revenue_consumption_share", &EconomyParams::k_revenue_consumption_share},
      {"EconomyParams.k_revenue_unemployment_yield", &EconomyParams::k_revenue_unemployment_yield},
      {"EconomyParams.k_revenue_price_yield", &EconomyParams::k_revenue_price_yield},
      {"EconomyParams.k_default_military_spending", &EconomyParams::k_default_military_spending},
      {"EconomyParams.k_placeholder_military_cost_per_region", &EconomyParams::k_placeholder_military_cost_per_region},
      {"EconomyParams.k_placeholder_army_growth_per_region", &EconomyParams::k_placeholder_army_growth_per_region},
      {"EconomyParams.k_placeholder_initial_army_strength", &EconomyParams::k_placeholder_initial_army_strength},
      {"EconomyParams.k_army_upkeep_per_strength", &EconomyParams::k_army_upkeep_per_strength},
      {"EconomyParams.k_personnel_per_strength", &EconomyParams::k_personnel_per_strength},
      {"EconomyParams.k_military_gdp_share_at_default", &EconomyParams::k_military_gdp_share_at_default},
      {"EconomyParams.k_army_supported_per_region", &EconomyParams::k_army_supported_per_region},
      {"EconomyParams.k_max_mobilization", &EconomyParams::k_max_mobilization},
      {"EconomyParams.k_default_readiness", &EconomyParams::k_default_readiness},
      {"EconomyParams.k_readiness_step", &EconomyParams::k_readiness_step},
      {"EconomyParams.k_research_readiness_factor", &EconomyParams::k_research_readiness_factor},
      {"EconomyParams.k_projection_research_base", &EconomyParams::k_projection_research_base},
      {"EconomyParams.k_deterrence_unrest", &EconomyParams::k_deterrence_unrest},
      {"EconomyParams.k_projection_unrest", &EconomyParams::k_projection_unrest},
      {"EconomyParams.k_military_unrest_cap", &EconomyParams::k_military_unrest_cap},
      {"EconomyParams.k_rebellion_unrest_threshold", &EconomyParams::k_rebellion_unrest_threshold},
      {"EconomyParams.k_rebellion_end_unrest", &EconomyParams::k_rebellion_end_unrest},
      {"EconomyParams.k_rebellion_spread_unrest_share", &EconomyParams::k_rebellion_spread_unrest_share},
      {"EconomyParams.k_rebellion_approval_penalty_share", &EconomyParams::k_rebellion_approval_penalty_share},
      {"EconomyParams.k_rebellion_army_tie_down_share", &EconomyParams::k_rebellion_army_tie_down_share},
      {"EconomyParams.k_rebel_army_share", &EconomyParams::k_rebel_army_share},
      {"EconomyParams.k_grumbling_unrest_threshold", &EconomyParams::k_grumbling_unrest_threshold},
      {"EconomyParams.k_protest_unrest_threshold", &EconomyParams::k_protest_unrest_threshold},
      {"EconomyParams.k_protest_approval_penalty_share", &EconomyParams::k_protest_approval_penalty_share},
      {"EconomyParams.k_riot_approval_penalty_share", &EconomyParams::k_riot_approval_penalty_share},
      {"EconomyParams.k_riot_gdp_loss_rate", &EconomyParams::k_riot_gdp_loss_rate},
      {"EconomyParams.k_riot_spread_unrest_share", &EconomyParams::k_riot_spread_unrest_share},
      {"EconomyParams.k_civil_war_army_tie_down_share", &EconomyParams::k_civil_war_army_tie_down_share},
      {"EconomyParams.k_civil_war_spread_unrest_share", &EconomyParams::k_civil_war_spread_unrest_share},
      {"EconomyParams.k_default_region_population", &EconomyParams::k_default_region_population},
      {"EconomyParams.k_population_growth_rate", &EconomyParams::k_population_growth_rate},
      {"EconomyParams.k_default_infrastructure", &EconomyParams::k_default_infrastructure},
      {"EconomyParams.k_default_infrastructure_investment", &EconomyParams::k_default_infrastructure_investment},
      {"EconomyParams.k_placeholder_infra_invest_cost_per_region", &EconomyParams::k_placeholder_infra_invest_cost_per_region},
      {"EconomyParams.k_placeholder_infra_invest_gain", &EconomyParams::k_placeholder_infra_invest_gain},
      {"EconomyParams.k_placeholder_infra_decay", &EconomyParams::k_placeholder_infra_decay},
      {"EconomyParams.k_neutral_program_spending", &EconomyParams::k_neutral_program_spending},
      {"EconomyParams.k_research_share_at_full", &EconomyParams::k_research_share_at_full},
      {"EconomyParams.k_default_education_investment", &EconomyParams::k_default_education_investment},
      {"EconomyParams.k_placeholder_edu_invest_cost_per_region", &EconomyParams::k_placeholder_edu_invest_cost_per_region},
      {"EconomyParams.k_placeholder_edu_invest_gain", &EconomyParams::k_placeholder_edu_invest_gain},
      {"EconomyParams.k_default_healthcare_investment", &EconomyParams::k_default_healthcare_investment},
      {"EconomyParams.k_placeholder_health_invest_cost_per_region", &EconomyParams::k_placeholder_health_invest_cost_per_region},
      {"EconomyParams.k_placeholder_health_invest_gain", &EconomyParams::k_placeholder_health_invest_gain},
      {"EconomyParams.k_default_anti_corruption_spending", &EconomyParams::k_default_anti_corruption_spending},
      {"EconomyParams.k_placeholder_anti_corruption_cost_per_region", &EconomyParams::k_placeholder_anti_corruption_cost_per_region},
      {"EconomyParams.k_placeholder_anti_corruption_reduction", &EconomyParams::k_placeholder_anti_corruption_reduction},
      {"EconomyParams.k_default_policing_spending", &EconomyParams::k_default_policing_spending},
      {"EconomyParams.k_placeholder_policing_cost_per_region", &EconomyParams::k_placeholder_policing_cost_per_region},
      {"EconomyParams.k_placeholder_policing_crime_reduction", &EconomyParams::k_placeholder_policing_crime_reduction},
      {"EconomyParams.k_placeholder_policing_unrest_reduction", &EconomyParams::k_placeholder_policing_unrest_reduction},
      {"EconomyParams.k_default_welfare_spending", &EconomyParams::k_default_welfare_spending},
      {"EconomyParams.k_placeholder_welfare_cost_per_region", &EconomyParams::k_placeholder_welfare_cost_per_region},
      {"EconomyParams.k_placeholder_welfare_unemployment_reduction", &EconomyParams::k_placeholder_welfare_unemployment_reduction},
      {"EconomyParams.k_default_research_spending", &EconomyParams::k_default_research_spending},
      {"EconomyParams.k_placeholder_research_cost_per_region", &EconomyParams::k_placeholder_research_cost_per_region},
      {"EconomyParams.k_placeholder_research_education_gain", &EconomyParams::k_placeholder_research_education_gain},
      {"EconomyParams.k_default_research_level", &EconomyParams::k_default_research_level},
      {"EconomyParams.k_research_level_gain", &EconomyParams::k_research_level_gain},
      {"EconomyParams.k_research_level_decay", &EconomyParams::k_research_level_decay},
      {"EconomyParams.k_research_production_factor", &EconomyParams::k_research_production_factor},
      {"EconomyParams.k_resource_primary_boost", &EconomyParams::k_resource_primary_boost},
      {"EconomyParams.k_resource_secondary_boost", &EconomyParams::k_resource_secondary_boost},
      {"EconomyParams.k_default_stability_spending", &EconomyParams::k_default_stability_spending},
      {"EconomyParams.k_placeholder_stability_cost_per_region", &EconomyParams::k_placeholder_stability_cost_per_region},
      {"EconomyParams.k_placeholder_stability_unrest_reduction", &EconomyParams::k_placeholder_stability_unrest_reduction},
      {"EconomyParams.k_default_agriculture_spending", &EconomyParams::k_default_agriculture_spending},
      {"EconomyParams.k_placeholder_agriculture_cost_per_region", &EconomyParams::k_placeholder_agriculture_cost_per_region},
      {"EconomyParams.k_placeholder_agriculture_food_gain", &EconomyParams::k_placeholder_agriculture_food_gain},
      {"EconomyParams.k_default_energy_spending", &EconomyParams::k_default_energy_spending},
      {"EconomyParams.k_placeholder_energy_cost_per_region", &EconomyParams::k_placeholder_energy_cost_per_region},
      {"EconomyParams.k_placeholder_energy_stock_gain", &EconomyParams::k_placeholder_energy_stock_gain},
      {"EconomyParams.k_default_materials_spending", &EconomyParams::k_default_materials_spending},
      {"EconomyParams.k_placeholder_materials_cost_per_region", &EconomyParams::k_placeholder_materials_cost_per_region},
      {"EconomyParams.k_placeholder_materials_stock_gain", &EconomyParams::k_placeholder_materials_stock_gain},
      {"EconomyParams.k_default_unemployment", &EconomyParams::k_default_unemployment},
      {"EconomyParams.k_unemployment_unrest_weight", &EconomyParams::k_unemployment_unrest_weight},
      {"EconomyParams.k_unemployment_adjust_step", &EconomyParams::k_unemployment_adjust_step},
      {"EconomyParams.k_unemployment_unrest_pressure", &EconomyParams::k_unemployment_unrest_pressure},
      {"EconomyParams.k_unemployment_gdp_drop_weight", &EconomyParams::k_unemployment_gdp_drop_weight},
      {"EconomyParams.k_unemployment_gdp_drop_cap", &EconomyParams::k_unemployment_gdp_drop_cap},
      {"EconomyParams.k_unemployment_shortage_weight", &EconomyParams::k_unemployment_shortage_weight},
      {"EconomyParams.k_unemployment_war_pressure", &EconomyParams::k_unemployment_war_pressure},
      {"EconomyParams.k_unemployment_rebellion_pressure", &EconomyParams::k_unemployment_rebellion_pressure},
      {"EconomyParams.k_unemployment_education_relief", &EconomyParams::k_unemployment_education_relief},
      {"EconomyParams.k_unemployment_investment_relief", &EconomyParams::k_unemployment_investment_relief},
      {"EconomyParams.k_unemployment_spending_relief", &EconomyParams::k_unemployment_spending_relief},
      {"EconomyParams.k_shortage_output_cut", &EconomyParams::k_shortage_output_cut},
      {"EconomyParams.k_approval_unemployment_weight", &EconomyParams::k_approval_unemployment_weight},
      {"EconomyParams.k_approval_unemployment_cap", &EconomyParams::k_approval_unemployment_cap},
      {"EconomyParams.k_default_debt", &EconomyParams::k_default_debt},
      {"EconomyParams.k_default_debt_repayment", &EconomyParams::k_default_debt_repayment},
      {"EconomyParams.k_debt_repayment_scale", &EconomyParams::k_debt_repayment_scale},
      {"EconomyParams.k_default_resource_stock", &EconomyParams::k_default_resource_stock},
      {"EconomyParams.k_food_empty_unrest", &EconomyParams::k_food_empty_unrest},
      {"EconomyParams.k_food_shortage_unrest", &EconomyParams::k_food_shortage_unrest},
      {"EconomyParams.k_energy_consumption_per_population", &EconomyParams::k_energy_consumption_per_population},
      {"EconomyParams.k_materials_consumption_per_population", &EconomyParams::k_materials_consumption_per_population},
      {"EconomyParams.k_resource_shortage_coverage_days", &EconomyParams::k_resource_shortage_coverage_days},
      {"EconomyParams.k_default_education", &EconomyParams::k_default_education},
      {"EconomyParams.k_education_gain_rate", &EconomyParams::k_education_gain_rate},
      {"EconomyParams.k_education_decay", &EconomyParams::k_education_decay},
      {"EconomyParams.k_education_low_threshold", &EconomyParams::k_education_low_threshold},
      {"EconomyParams.k_education_low_unrest", &EconomyParams::k_education_low_unrest},
      {"EconomyParams.k_default_healthcare", &EconomyParams::k_default_healthcare},
      {"EconomyParams.k_healthcare_gain_rate", &EconomyParams::k_healthcare_gain_rate},
      {"EconomyParams.k_healthcare_decay", &EconomyParams::k_healthcare_decay},
      {"EconomyParams.k_healthcare_low_threshold", &EconomyParams::k_healthcare_low_threshold},
      {"EconomyParams.k_healthcare_low_unrest", &EconomyParams::k_healthcare_low_unrest},
      {"EconomyParams.k_healthcare_low_growth_factor", &EconomyParams::k_healthcare_low_growth_factor},
      {"EconomyParams.k_default_corruption", &EconomyParams::k_default_corruption},
      {"EconomyParams.k_corruption_spend_rate", &EconomyParams::k_corruption_spend_rate},
      {"EconomyParams.k_corruption_high_threshold", &EconomyParams::k_corruption_high_threshold},
      {"EconomyParams.k_corruption_high_unrest", &EconomyParams::k_corruption_high_unrest},
      {"EconomyParams.k_corruption_unrest_ramp", &EconomyParams::k_corruption_unrest_ramp},
      {"EconomyParams.k_default_approval", &EconomyParams::k_default_approval},
      {"EconomyParams.k_approval_unrest_weight", &EconomyParams::k_approval_unrest_weight},
      {"EconomyParams.k_approval_spend_weight", &EconomyParams::k_approval_spend_weight},
      {"EconomyParams.k_approval_adjust_step", &EconomyParams::k_approval_adjust_step},
      {"EconomyParams.k_approval_low_threshold", &EconomyParams::k_approval_low_threshold},
      {"EconomyParams.k_approval_low_unrest", &EconomyParams::k_approval_low_unrest},
      {"EconomyParams.k_approval_low_income_penalty", &EconomyParams::k_approval_low_income_penalty},
      {"EconomyParams.k_approval_broke_penalty", &EconomyParams::k_approval_broke_penalty},
      {"EconomyParams.k_approval_debt_weight", &EconomyParams::k_approval_debt_weight},
      {"EconomyParams.k_approval_debt_penalty_cap", &EconomyParams::k_approval_debt_penalty_cap},
      {"EconomyParams.k_approval_living_weight", &EconomyParams::k_approval_living_weight},
      {"EconomyParams.k_approval_living_cap", &EconomyParams::k_approval_living_cap},
      {"EconomyParams.k_default_inflation", &EconomyParams::k_default_inflation},
      {"EconomyParams.k_inflation_min", &EconomyParams::k_inflation_min},
      {"EconomyParams.k_inflation_max", &EconomyParams::k_inflation_max},
      {"EconomyParams.k_inflation_debt_weight", &EconomyParams::k_inflation_debt_weight},
      {"EconomyParams.k_inflation_debt_scale", &EconomyParams::k_inflation_debt_scale},
      {"EconomyParams.k_inflation_spend_weight", &EconomyParams::k_inflation_spend_weight},
      {"EconomyParams.k_inflation_adjust_step", &EconomyParams::k_inflation_adjust_step},
      {"EconomyParams.k_inflation_price_weight", &EconomyParams::k_inflation_price_weight},
      {"EconomyParams.k_inflation_purchasing_power", &EconomyParams::k_inflation_purchasing_power},
      {"EconomyParams.k_approval_inflation_weight", &EconomyParams::k_approval_inflation_weight},
      {"EconomyParams.k_approval_inflation_cap", &EconomyParams::k_approval_inflation_cap},
      {"EconomyParams.k_inflation_high_threshold", &EconomyParams::k_inflation_high_threshold},
      {"EconomyParams.k_inflation_high_unrest", &EconomyParams::k_inflation_high_unrest},
      {"EconomyParams.k_default_interest_rate", &EconomyParams::k_default_interest_rate},
      {"EconomyParams.k_interest_rate_base", &EconomyParams::k_interest_rate_base},
      {"EconomyParams.k_interest_rate_adjust_step", &EconomyParams::k_interest_rate_adjust_step},
      {"EconomyParams.k_interest_debt_weight", &EconomyParams::k_interest_debt_weight},
      {"EconomyParams.k_interest_rate_days_per_year", &EconomyParams::k_interest_rate_days_per_year},
      {"EconomyParams.k_default_crime", &EconomyParams::k_default_crime},
      {"EconomyParams.k_crime_base", &EconomyParams::k_crime_base},
      {"EconomyParams.k_crime_unemployment_weight", &EconomyParams::k_crime_unemployment_weight},
      {"EconomyParams.k_crime_adjust_step", &EconomyParams::k_crime_adjust_step},
      {"EconomyParams.k_crime_high_threshold", &EconomyParams::k_crime_high_threshold},
      {"EconomyParams.k_crime_high_unrest", &EconomyParams::k_crime_high_unrest},
      {"EconomyParams.k_default_region_gdp", &EconomyParams::k_default_region_gdp},
      {"EconomyParams.k_gdp_infra_rate", &EconomyParams::k_gdp_infra_rate},
      {"EconomyParams.k_gdp_education_rate", &EconomyParams::k_gdp_education_rate},
      {"EconomyParams.k_gdp_unemployment_rate", &EconomyParams::k_gdp_unemployment_rate},
      {"EconomyParams.k_gdp_unrest_rate", &EconomyParams::k_gdp_unrest_rate},
      {"EconomyParams.k_gdp_inflation_penalty_rate", &EconomyParams::k_gdp_inflation_penalty_rate},
      {"EconomyParams.k_gdp_corruption_penalty_rate", &EconomyParams::k_gdp_corruption_penalty_rate},
      {"EconomyParams.k_gdp_healthcare_threshold", &EconomyParams::k_gdp_healthcare_threshold},
      {"EconomyParams.k_gdp_healthcare_penalty_rate", &EconomyParams::k_gdp_healthcare_penalty_rate},
      {"EconomyParams.k_gdp_education_threshold", &EconomyParams::k_gdp_education_threshold},
      {"EconomyParams.k_gdp_education_penalty_rate", &EconomyParams::k_gdp_education_penalty_rate},
      {"EconomyParams.k_gdp_crime_penalty_rate", &EconomyParams::k_gdp_crime_penalty_rate},
      {"EconomyParams.k_gdp_unrest_threshold", &EconomyParams::k_gdp_unrest_threshold},
      {"EconomyParams.k_gdp_unrest_penalty_rate", &EconomyParams::k_gdp_unrest_penalty_rate},
      {"EconomyParams.k_gdp_energy_empty_penalty_rate", &EconomyParams::k_gdp_energy_empty_penalty_rate},
      {"EconomyParams.k_domestic_shortage_price", &EconomyParams::k_domestic_shortage_price},
      {"EconomyParams.k_domestic_surplus_ease", &EconomyParams::k_domestic_surplus_ease},
      {"EconomyParams.k_gdp_domestic_price_rate", &EconomyParams::k_gdp_domestic_price_rate},
      {"EconomyParams.k_gdp_materials_empty_penalty_rate", &EconomyParams::k_gdp_materials_empty_penalty_rate},
      {"EconomyParams.k_gdp_energy_shortage_penalty_rate", &EconomyParams::k_gdp_energy_shortage_penalty_rate},
      {"EconomyParams.k_gdp_materials_shortage_penalty_rate", &EconomyParams::k_gdp_materials_shortage_penalty_rate},
      {"EconomyParams.k_gdp_tax_burden_rate", &EconomyParams::k_gdp_tax_burden_rate},
      {"EconomyParams.k_gdp_budget_spend_rate", &EconomyParams::k_gdp_budget_spend_rate},
      {"EconomyParams.k_gdp_debt_ratio_rate", &EconomyParams::k_gdp_debt_ratio_rate},
      {"EconomyParams.k_gdp_program_rate", &EconomyParams::k_gdp_program_rate},
      {"EconomyParams.k_sector_agriculture_share", &EconomyParams::k_sector_agriculture_share},
      {"EconomyParams.k_sector_industry_share", &EconomyParams::k_sector_industry_share},
      {"EconomyParams.k_sector_services_share", &EconomyParams::k_sector_services_share},
      {"EconomyParams.k_sector_spend_weight", &EconomyParams::k_sector_spend_weight},
      {"EconomyParams.k_gdp_sector_rate", &EconomyParams::k_gdp_sector_rate},
      {"EconomyParams.k_gdp_trend_investment", &EconomyParams::k_gdp_trend_investment},
      {"EconomyParams.k_gdp_trend_fiscal", &EconomyParams::k_gdp_trend_fiscal},
      {"EconomyParams.k_gdp_trend_debt", &EconomyParams::k_gdp_trend_debt},
      {"EconomyParams.k_gdp_trend_cap", &EconomyParams::k_gdp_trend_cap},
      {"EconomyParams.k_ai_slider_step", &EconomyParams::k_ai_slider_step},
      {"EconomyParams.k_ai_tax_min", &EconomyParams::k_ai_tax_min},
      {"EconomyParams.k_ai_tax_max", &EconomyParams::k_ai_tax_max},
      {"EconomyParams.k_ai_spend_min", &EconomyParams::k_ai_spend_min},
      {"EconomyParams.k_ai_spend_max", &EconomyParams::k_ai_spend_max},
      {"EconomyParams.k_ai_military_min", &EconomyParams::k_ai_military_min},
      {"EconomyParams.k_ai_military_max", &EconomyParams::k_ai_military_max},
      {"EconomyParams.k_ai_program_max", &EconomyParams::k_ai_program_max},
      {"EconomyParams.k_ai_repay_max", &EconomyParams::k_ai_repay_max},
      {"EconomyParams.k_ai_pressure_deadband", &EconomyParams::k_ai_pressure_deadband},
      {"EconomyParams.k_ai_deficit_gdp_fraction", &EconomyParams::k_ai_deficit_gdp_fraction},
      {"EconomyParams.k_ai_deficit_min_scale", &EconomyParams::k_ai_deficit_min_scale},
      {"EconomyParams.k_ai_debt_ignore_ratio", &EconomyParams::k_ai_debt_ignore_ratio},
      {"EconomyParams.k_ai_inflation_full_gap", &EconomyParams::k_ai_inflation_full_gap},
      {"EconomyParams.k_ai_unemployment_full_gap", &EconomyParams::k_ai_unemployment_full_gap},
      {"EconomyParams.k_ai_approval_full_gap", &EconomyParams::k_ai_approval_full_gap},
      {"EconomyParams.k_ai_growth_deadzone", &EconomyParams::k_ai_growth_deadzone},
      {"EconomyParams.k_ai_growth_full", &EconomyParams::k_ai_growth_full},
      {"EconomyParams.k_net_export_rate", &EconomyParams::k_net_export_rate},
      {"EconomyParams.k_trade_food_price", &EconomyParams::k_trade_food_price},
      {"EconomyParams.k_trade_energy_price", &EconomyParams::k_trade_energy_price},
      {"EconomyParams.k_trade_materials_price", &EconomyParams::k_trade_materials_price},
      {"EconomyParams.k_trade_shortage_premium", &EconomyParams::k_trade_shortage_premium},
      {"EconomyParams.k_trade_import_dependence", &EconomyParams::k_trade_import_dependence},
      {"EconomyParams.k_trade_surplus_discount", &EconomyParams::k_trade_surplus_discount},
      {"EconomyParams.k_trade_export_ease", &EconomyParams::k_trade_export_ease},
      {"EconomyParams.k_trade_relation_discount", &EconomyParams::k_trade_relation_discount},
      {"EconomyParams.k_trade_price_min_factor", &EconomyParams::k_trade_price_min_factor},
      {"EconomyParams.k_trade_price_max_factor", &EconomyParams::k_trade_price_max_factor},
      {"EconomyParams.k_default_relation", &EconomyParams::k_default_relation},
      {"EconomyParams.k_default_stance", &EconomyParams::k_default_stance},
      {"EconomyParams.k_relation_stance_step", &EconomyParams::k_relation_stance_step},
      {"EconomyParams.k_relation_decay_step", &EconomyParams::k_relation_decay_step},
      {"EconomyParams.k_relation_hostile_threshold", &EconomyParams::k_relation_hostile_threshold},
      {"EconomyParams.k_relation_friendly_threshold", &EconomyParams::k_relation_friendly_threshold},
      {"EconomyParams.k_alliance_relation_target", &EconomyParams::k_alliance_relation_target},
      {"EconomyParams.k_alliance_relation_step", &EconomyParams::k_alliance_relation_step},
      {"EconomyParams.k_aid_relation_per_treasury_unit", &EconomyParams::k_aid_relation_per_treasury_unit},
      {"EconomyParams.k_sanction_relation_step", &EconomyParams::k_sanction_relation_step},
      {"EconomyParams.k_pact_relation_lift", &EconomyParams::k_pact_relation_lift},
      {"EconomyParams.k_pact_relation_target", &EconomyParams::k_pact_relation_target},
      {"EconomyParams.k_pact_income_rate", &EconomyParams::k_pact_income_rate},
      {"EconomyParams.k_pact_price_bonus", &EconomyParams::k_pact_price_bonus},
      {"EconomyParams.k_pact_accept_relation", &EconomyParams::k_pact_accept_relation},
      {"EconomyParams.k_pact_cancel_penalty", &EconomyParams::k_pact_cancel_penalty},
  };
  std::vector<TuningEntry> out;
  out.reserve(std::size(slots));
  for (const auto& s : slots) out.push_back({s.name, s.value, *s.value});
  return out;
}

} // namespace

std::span<const TuningEntry> tuning_entries() {
  static const std::vector<TuningEntry> entries = build();
  return entries;
}

RulesLoadResult load_tuning_csv(std::string_view text) {
  const auto entries = tuning_entries();
  std::unordered_map<std::string_view, std::size_t> by_name;
  for (std::size_t i = 0; i < entries.size(); ++i) by_name.emplace(entries[i].name, i);
  const auto fail = [](std::size_t row, const std::string& what) {
    RulesLoadResult r;
    r.ok = false;
    r.error = "tuning.csv" + (row > 0 ? " row " + std::to_string(row) : std::string()) + ": " + what;
    return r;
  };
  const auto trim = [](std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
  };
  std::vector<std::pair<std::size_t, double>> sets;
  bool header = false;
  std::size_t row = 0;
  std::size_t pos = 0;
  while (pos < text.size()) {
    auto end = text.find('\n', pos);
    if (end == std::string_view::npos) end = text.size();
    const auto line = trim(text.substr(pos, end - pos));
    pos = end + 1;
    if (line.empty() || line.front() == '#') continue;
    if (!header) {
      if (line != "name,value") return fail(0, "header should be: name,value");
      header = true;
      continue;
    }
    ++row;
    const auto comma = line.find(',');
    if (comma == std::string_view::npos) return fail(row, "needs name,value");
    const auto name = trim(line.substr(0, comma));
    const auto value = trim(line.substr(comma + 1));
    const auto it = by_name.find(name);
    if (it == by_name.end()) return fail(row, "unknown constant " + std::string(name));
    double v = 0.0;
    const auto r = std::from_chars(value.data(), value.data() + value.size(), v);
    if (r.ec != std::errc{} || r.ptr != value.data() + value.size() || !std::isfinite(v)) {
      return fail(row, "bad value for " + std::string(name));
    }
    sets.emplace_back(it->second, v);
  }
  if (!header) return fail(0, "empty file");
  for (const auto& [i, v] : sets) *entries[i].value = v;
  return {};
}

std::string tuning_csv() {
  std::string out =
      "# Tuning constants (fix log item 28). Struct.k_name,value; any subset may be\n"
      "# listed. Each constant's meaning is documented where it is declared, in\n"
      "# src/sim/include/gsg/sim/*.hpp. Most are PLACEHOLDERS awaiting calibration.\n"
      "name,value\n";
  char buf[64];
  for (const auto& e : tuning_entries()) {
    const auto r = std::to_chars(buf, buf + sizeof(buf), *e.value, std::chars_format::fixed);
    out += std::string(e.name) + "," + std::string(buf, r.ptr) + "\n";
  }
  return out;
}

void reset_tuning() noexcept {
  for (const auto& e : tuning_entries()) *e.value = e.default_value;
}

} // namespace gsg
