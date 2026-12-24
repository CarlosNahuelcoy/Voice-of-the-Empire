"""Writes the mod's empire report: event vote.4 and the scripted effects it uses.

The report is everything a player can see about their own empire, written to game.log as VOTE;rep_...
lines between VOTE;rep_begin and VOTE;rep_end, which the DLL turns into the adviser's briefing.
Keys that the game has many of (planet designations, citizenship types, living standards, tradition
trees, ascension perks) are read from the installed game so the lists are complete.

usage: python gen_report.py <Stellaris folder> <mod folder>
"""
import os
import re
import sys

game, mod = sys.argv[1], sys.argv[2]


def keys(folder, pattern=r'^([a-z][a-z0-9_]*)\s*=\s*\{'):
    out = []
    path = os.path.join(game, 'common', folder)
    for name in sorted(os.listdir(path)):
        if not name.endswith('.txt'):
            continue
        with open(os.path.join(path, name), encoding='utf-8-sig', errors='replace') as f:
            for line in f:
                m = re.match(pattern, line)
                if m and m.group(1) not in out:
                    out.append(m.group(1))
    return out


def blocks(folder):
    """Top-level blocks of every file in a folder: [(key, body)]."""
    out = []
    path = os.path.join(game, 'common', folder)
    for name in sorted(os.listdir(path)):
        if not name.endswith('.txt'):
            continue
        with open(os.path.join(path, name), encoding='utf-8-sig', errors='replace') as f:
            text = re.sub(r'#[^\n]*', '', f.read())
        i = 0
        while True:
            m = re.compile(r'(?m)^([A-Za-z][A-Za-z0-9_]*)\s*=\s*\{').search(text, i)
            if not m:
                break
            depth, j = 0, m.end() - 1
            while j < len(text):
                if text[j] == '{':
                    depth += 1
                elif text[j] == '}':
                    depth -= 1
                    if depth == 0:
                        break
                j += 1
            out.append((m.group(1), text[m.end():j]))
            i = j + 1
    return out


def policies():
    """(policy, option name, first policy flag) for every policy option that has a flag."""
    out = []
    for key, body in blocks('policies'):
        for opt in re.finditer(r'option\s*=\s*\{', body):
            depth, j = 0, opt.end() - 1
            while j < len(body):
                depth += body[j] == '{'
                depth -= body[j] == '}'
                if depth == 0:
                    break
                j += 1
            o = body[opt.end():j]
            name = re.search(r'name\s*=\s*"?([A-Za-z0-9_]+)', o)
            flag = re.search(r'policy_flags\s*=\s*\{\s*([A-Za-z0-9_]+)', o)
            if name and flag:
                out.append((key, name.group(1), flag.group(1)))
    return out


designations = [k for k in keys('colony_types') if k.startswith('col_')]
technologies = [k for k, _ in blocks('technology')]
repeatable = {k for k, b in blocks('technology') if re.search(r'(?m)^\s*levels\s*=', b)}
special_projects = sorted({m for _, b in blocks('special_projects') for m in re.findall(r'(?m)^(?:\t| {1,4})key\s*=\s*"?([A-Za-z0-9_]+)', b)})
edicts = [k for k, _ in blocks('edicts') if k != 'inline_script']
policy_options = policies()
resources = [k for k, _ in blocks('strategic_resources')]
base_resources = {'energy', 'minerals', 'food', 'consumer_goods', 'alloys', 'unity', 'influence',
                  'physics_research', 'society_research', 'engineering_research'}
extra_resources = [r for r in resources if r not in base_resources]
market_resources = ['energy', 'minerals', 'food', 'consumer_goods', 'alloys', 'volatile_motes', 'exotic_gases', 'rare_crystals',
                    'sr_living_metal', 'sr_zro', 'sr_dark_matter', 'nanites']
starbase_sizes = ['starbase_citadel', 'starbase_starfortress', 'starbase_starhold', 'starbase_starport']
citizenship = [k for k in keys('species_rights/citizenship_types') if k.startswith('citizenship_')]
living = [k for k in keys('species_rights/living_standards') if k.startswith('living_standard_')]
slavery = [k for k in keys('species_rights/slavery_types') if k.startswith('slavery_')]
traditions = [k for k in keys('traditions') if k.endswith('_adopt')]
finished_trees = sorted({k[:-len('_finish')] for k in keys('traditions') if k.endswith('_finish')})
perks = [k for k in keys('ascension_perks') if k.startswith('ap_')]

# Whether an expansion is installed decides what the adviser may recommend.
expansions = ['Federations', 'Megacorp', 'Nemesis', 'Overlord', 'Apocalypse', 'The Machine Age',
              'Galactic Paragons', 'BioGenesis', 'Leviathans Story Pack', 'Distant Stars Story Pack',
              'Ancient Relics Story Pack', 'First Contact Story Pack', 'Cosmic Storms', 'Grand Archive', 'Nomads',
              'Astral Planes', 'Shadows of the Shroud']

# The goal of a war, which says what a status quo would do. Total wars all end alike: one line for them.
war_goals = blocks('war_goals')
total_goals = [k for k, b in war_goals if re.search(r'\btotal_war\s*=\s*yes', b)]
normal_goals = [k for k, _ in war_goals if k not in total_goals]

attitudes = ['friendly', 'cordial', 'protective', 'loyal', 'neutral', 'patronizing', 'domineering', 'dismissive',
             'unfriendly', 'hostile', 'angry', 'rival', 'threatened', 'disloyal', 'belligerent', 'imperious',
             'arrogant', 'enigmatic', 'berserker', 'overlord', 'custodial']
attitude_trigger = {a: 'is_%s_to' % a for a in attitudes}
attitude_trigger['rival'] = 'is_rival'
attitude_trigger['neutral'] = 'is_neutral_to'
powers = ['overwhelming', 'superior', 'equivalent', 'inferior', 'pathetic']


def chain(items, cond, line, indent='\t'):
    """if / else_if over items: logs the first that matches."""
    out = []
    for i, k in enumerate(items):
        out.append('%s%s = { limit = { %s } log = "%s" }' % (indent, 'if' if i == 0 else 'else_if', cond(k), line(k)))
    return '\n'.join(out)


def each(items, cond, line, indent='\t'):
    """One independent check per item: logs every one that matches."""
    return '\n'.join('%sif = { limit = { %s } log = "%s" }' % (indent, cond(k), line(k)) for k in items)


def known_power(category, intel):
    """How strong they are next to us, only if the game shows it to the player: it depends on the intel on them.
    With stale intel the game shows an old value and the script would give the present one: left out."""
    return ('\tif = {\n\t\tlimit = { root = { has_intel = { who = prev intel = %s } } }\n%s\n\t}'
            % (intel, chain(powers, lambda p: 'relative_power = { who = root category = %s value = %s }' % (category, p),
                                   lambda p: 'VOTE;rep_cpow;%s;%s' % (category, p), '\t\t')))


def policy_chains():
    by_policy = {}
    for key, name, flag in policy_options:
        by_policy.setdefault(key, []).append((name, flag))
    out = []
    for key, opts in by_policy.items():
        seen, items = set(), []
        for name, flag in opts:
            if flag not in seen:
                seen.add(flag)
                items.append((name, flag))
        out.append(chain(items, lambda o: 'has_policy_flag = %s' % o[1], lambda o, k=key: 'VOTE;rep_pol;%s;%s' % (k, o[0])))
    return '\n'.join(out)


def resource_lines():
    out = []
    for r in extra_resources:
        out.append('\texport_resource_stockpile_to_variable = { resource = %s variable = vote_r_s }' % r)
        out.append('\texport_resource_income_to_variable = { resource = %s variable = vote_r_i }' % r)
        out.append('\tlog = "VOTE;rep_res;%s;[This.vote_r_s];[This.vote_r_i]"' % r)
    return '\n'.join(out)


def market_lines():
    out = []
    for r in market_resources:
        out.append('\tif = { limit = { can_buy_on_market = %s } ' % r +
                   'export_trigger_value_to_variable = { trigger = market_resource_price parameters = { resource = %s amount = 100 trade_type = market_buy } variable = vote_r_buy } ' % r +
                   'export_trigger_value_to_variable = { trigger = market_resource_price parameters = { resource = %s amount = 100 trade_type = market_sell } variable = vote_r_sell } ' % r +
                   'log = "VOTE;rep_mkt;%s;[This.vote_r_buy];[This.vote_r_sell]" }' % r)
    return '\n'.join(out)


levels = [('0.8', 'very high'), ('0.6', 'high'), ('0.4', 'medium'), ('0.2', 'low')]

# The pieces of the event. They are written into the event itself, not into scripted effects: there
# the game takes [..] for parameter blocks and deletes it from the log lines.
L = [
    chain(designations, lambda k: 'has_designation = %s' % k, lambda k: 'VOTE;rep_pdes;%s' % k),
    chain(citizenship, lambda k: 'has_citizenship_type = { country = root type = %s }' % k, lambda k: 'VOTE;rep_scit;%s' % k),
    chain(living, lambda k: 'has_living_standard = { country = root type = %s }' % k, lambda k: 'VOTE;rep_sliv;%s' % k),
    chain(slavery, lambda k: 'has_slavery_type = { country = root type = %s }' % k, lambda k: 'VOTE;rep_sslave;%s' % k),
    each(traditions, lambda k: 'has_tradition = %s' % k, lambda k: 'VOTE;rep_trad;%s' % k),
    each(perks, lambda k: 'has_ascension_perk = %s' % k, lambda k: 'VOTE;rep_perk;%s' % k),
    each(technologies, lambda k: 'is_researching_technology = %s' % k, lambda k: 'VOTE;rep_tech;%s' % k),
    each(technologies, lambda k: 'has_tech_option = %s' % k, lambda k: 'VOTE;rep_topt;%s' % k),
    each(special_projects, lambda k: 'is_researching_special_project = %s' % k, lambda k: 'VOTE;rep_proj;%s' % k),
    each(edicts, lambda k: 'has_edict = %s' % k, lambda k: 'VOTE;rep_edict;%s' % k),
    policy_chains(),
    resource_lines(),
    market_lines(),
    chain(starbase_sizes, lambda k: 'has_starbase_size >= %s' % k, lambda k: 'VOTE;rep_sbsize;%s' % k),
    chain(levels, lambda l: 'faction_approval >= %s' % l[0], lambda l: 'VOTE;rep_fapp;%s' % l[1]) + '\n\telse = { log = "VOTE;rep_fapp;very low" }',
    chain(levels, lambda l: 'support >= %s' % l[0], lambda l: 'VOTE;rep_fsup;%s' % l[1]) + '\n\telse = { log = "VOTE;rep_fsup;very low" }',
    chain(attitudes, lambda a: '%s = root' % attitude_trigger[a], lambda a: 'VOTE;rep_catt;%s' % a),
    known_power('fleet', 'relative_fleet'),
    known_power('economy', 'intel_economy_relative_power'),
    known_power('technology', 'intel_tech_relative_power'),
    known_power('all', 'relative_power'),
]
exhaustion = [('0.95', 'nearly 100%'), ('0.75', 'over 75%'), ('0.5', 'over 50%'), ('0.25', 'over 25%')]
goals = [chain(normal_goals, lambda k, w=w: 'using_war_goal = { type = %s owner = %s }' % (k, w), lambda k, w=w: 'VOTE;rep_wgoal;%s;%s' % (w, k))
         + '\n\telse_if = { limit = { OR = { %s } } log = "VOTE;rep_wgoal;%s;total" }'
         % (' '.join('using_war_goal = { type = %s owner = %s }' % (k, w) for k in total_goals), w) for w in ('attacker', 'defender')]
war = goals + [chain(exhaustion, lambda l, w=w: '%s_war_exhaustion >= %s' % (w, l[0]), lambda l, w=w: 'VOTE;rep_wexh;%s;%s' % (w, l[1]))
       + '\n\telse = { log = "VOTE;rep_wexh;%s;low" }' % w for w in ('attacker', 'defender')]
front = ['''	log = "VOTE;rep_front;[This.GetName]"
	every_neighbor_system = {
		log = "VOTE;rep_near;[This.GetName]"
		if = { limit = { exists = space_owner } space_owner = {
			if = { limit = { OR = { is_same_value = root has_communications = root } } log = "VOTE;rep_nown;[This.GetName]" }
			else = { log = "VOTE;rep_nown;an unknown empire" }
		} }
		if = { limit = { exists = space_owner space_owner = { is_same_value = root } } log = "VOTE;rep_nflag;ours" }
		if = { limit = { NOT = { has_access_fleet = root } } log = "VOTE;rep_nflag;no_access" }
		if = { limit = { exists = starbase starbase = { exists = controller controller = { is_at_war_with = root } } } log = "VOTE;rep_nflag;enemy_held" }
	}''']
dlc = ['\tlog = "VOTE;rep_dlc;base"\n' + each(expansions, lambda k: 'host_has_dlc = "%s"' % k, lambda k: 'VOTE;rep_dlc;%s' % k)]
finished = each(finished_trees, lambda k: 'has_tradition = %s_finish' % k, lambda k: 'VOTE;rep_tradfin;%s' % k)
pieces = {
    'expansions': dlc,
    'war': war, 'front': front,
    'designation': L[0:1], 'species_rights': L[1:4], 'traditions': [finished] + L[4:6], 'research': L[6:9], 'edicts': L[9:10],
    'policies': L[10:11], 'resources': L[11:12], 'market': L[12:13], 'starbase_size': L[13:14], 'faction': L[14:16],
    'contact': L[16:21],
}

flags = [
    ('war', 'is_at_war_with = root'),
    ('exterminator', 'is_homicidal = yes'),
    ('they_rival_us', 'has_rival = root'),
    ('we_rival_them', 'root = { has_rival = prev }'),
    ('defensive_pact', 'has_defensive_pact = root'),
    ('non_aggression_pact', 'has_non_aggression_pact = root'),
    ('commercial_pact', 'has_commercial_pact = root'),
    ('research_agreement', 'has_research_agreement = root'),
    ('migration_treaty', 'has_migration_access = root'),
    ('embassy', 'has_embassy = root'),
    ('same_federation', 'is_in_federation_with = root'),
    ('guarantees_us', 'is_guaranteeing = root'),
    ('we_guarantee_them', 'root = { is_guaranteeing = prev }'),
    ('neighbour', 'is_neighbor_of = root'),
    ('closed_borders', 'has_closed_borders = root'),
]
flag_lines = '\n'.join('\t\t\tif = { limit = { %s } log = "VOTE;rep_cflag;%s" }' % (c, f) for f, c in flags)

event = '''namespace = vote

# Generated by tools/gen_report.py: do not edit by hand.
# vote.4: the adviser's briefing. Everything the player can see about their own empire, written to
# game.log for the DLL. Fired when the adviser window opens and before each answer.
country_event = {
	id = vote.4
	hide_window = yes
	is_triggered_only = yes
	immediate = {
		log = "VOTE;rep_begin"
		set_variable = { which = vote_r_n value = 0 }
		export_trigger_value_to_variable = { trigger = empire_sprawl variable = vote_r_sprawl rounded = yes }
		export_trigger_value_to_variable = { trigger = count_owned_pop_amount variable = vote_r_pops rounded = yes }
		export_trigger_value_to_variable = { trigger = fleet_power variable = vote_r_fleet rounded = yes }
		export_trigger_value_to_variable = { trigger = max_naval_capacity variable = vote_r_naval rounded = yes }
		export_trigger_value_to_variable = { trigger = num_unemployed variable = vote_r_unemployed rounded = yes }
		log = "VOTE;rep_country;capital=[This.Capital.GetName];sprawl=[This.vote_r_sprawl];pops=[This.vote_r_pops];fleet_power=[This.vote_r_fleet];naval_capacity=[This.vote_r_naval];unemployed=[This.vote_r_unemployed]"
		if = { limit = { is_at_war = yes } log = "VOTE;rep_flag;at_war" }
		if = { limit = { is_subject = yes } log = "VOTE;rep_flag;is_subject" }
		if = { limit = { is_overlord = yes } log = "VOTE;rep_flag;has_subjects" }
		if = { limit = { used_naval_capacity_percent > 1 } log = "VOTE;rep_flag;over_naval_capacity" }
		vote_report_expansions = yes
		vote_report_traditions = yes
		vote_report_research = yes
		vote_report_edicts = yes
		vote_report_policies = yes
		vote_report_resources = yes
		export_trigger_value_to_variable = { trigger = controlled_systems variable = vote_r_systems rounded = yes }
		export_trigger_value_to_variable = { trigger = used_naval_capacity_percent variable = vote_r_navpct }
		log = "VOTE;rep_country2;systems=[This.vote_r_systems];naval_used=[This.vote_r_navpct]"
		if = { limit = { can_buy_on_market = minerals } vote_report_market = yes }
		else = { log = "VOTE;rep_flag;no_market" }
		if = { limit = { has_federation = yes } log = "VOTE;rep_fed;[This.Federation.GetName]" }
		if = { limit = { is_federation_leader = yes } log = "VOTE;rep_flag;federation_leader" }
		if = { limit = { is_galactic_community_member = yes } log = "VOTE;rep_flag;galactic_community" }
		if = { limit = { is_part_of_galactic_council = yes } log = "VOTE;rep_flag;galactic_council" }
		if = { limit = { is_galactic_custodian = yes } log = "VOTE;rep_flag;custodian" }
		if = { limit = { is_galactic_emperor = yes } log = "VOTE;rep_flag;emperor" }
		every_subject = { log = "VOTE;rep_subject;[This.GetName]" }
		every_pop_faction = {
			log = "VOTE;rep_faction;[This.GetName]"
			vote_report_faction = yes
		}
		every_situation = { log = "VOTE;rep_situation;[This.GetName];[This.GetProgress]" }
		every_owned_megastructure = { log = "VOTE;rep_mega;[This.GetName];[This.System.GetName]" }
		every_owned_starbase = {
			limit = { has_starbase_size >= starbase_starport }
			log = "VOTE;rep_starbase;[This.GetName]"
			vote_report_starbase_size = yes
			if = { limit = { exists = controller NOT = { controller = { is_same_value = root } } } log = "VOTE;rep_sbflag;occupied" }
		}

		every_owned_planet = {
			export_trigger_value_to_variable = { trigger = planet_size variable = vote_r_size rounded = yes }
			export_trigger_value_to_variable = { trigger = count_owned_pop_amount variable = vote_r_pops rounded = yes }
			export_trigger_value_to_variable = { trigger = planet_stability variable = vote_r_stab rounded = yes }
			export_trigger_value_to_variable = { trigger = free_housing variable = vote_r_housing rounded = yes }
			export_trigger_value_to_variable = { trigger = free_jobs variable = vote_r_jobs rounded = yes }
			export_trigger_value_to_variable = { trigger = num_unemployed variable = vote_r_unemp rounded = yes }
			export_trigger_value_to_variable = { trigger = count_owned_pop_amount parameters = { limit = { is_enslaved = yes } } variable = vote_r_slaves rounded = yes }
			export_trigger_value_to_variable = { trigger = free_amenities variable = vote_r_amen rounded = yes }
			export_trigger_value_to_variable = { trigger = planet_crime variable = vote_r_crime rounded = yes }
			export_trigger_value_to_variable = { trigger = planet_devastation variable = vote_r_dev rounded = yes }
			# Colonies keep variables in their planet, which the log text cannot read: pass them through the country.
			root = {
				set_variable = { which = vote_r_size value = prev.vote_r_size }
				set_variable = { which = vote_r_pops value = prev.vote_r_pops }
				set_variable = { which = vote_r_stab value = prev.vote_r_stab }
				set_variable = { which = vote_r_housing value = prev.vote_r_housing }
				set_variable = { which = vote_r_jobs value = prev.vote_r_jobs }
				set_variable = { which = vote_r_unemp value = prev.vote_r_unemp }
				set_variable = { which = vote_r_slaves value = prev.vote_r_slaves }
				set_variable = { which = vote_r_amen value = prev.vote_r_amen }
				set_variable = { which = vote_r_crime value = prev.vote_r_crime }
				set_variable = { which = vote_r_dev value = prev.vote_r_dev }
			}
			log = "VOTE;rep_planet;name=[This.GetName];class=[This.GetClassName];system=[This.System.GetName];size=[Root.vote_r_size];pops=[Root.vote_r_pops];stability=[Root.vote_r_stab];free_housing=[Root.vote_r_housing];free_jobs=[Root.vote_r_jobs];unemployed=[Root.vote_r_unemp];slaves=[Root.vote_r_slaves];free_amenities=[Root.vote_r_amen];crime=[Root.vote_r_crime];devastation=[Root.vote_r_dev]"
			vote_report_designation = yes
			if = { limit = { is_capital = yes } log = "VOTE;rep_pflag;capital" }
			if = { limit = { is_under_colonization = yes } log = "VOTE;rep_pflag;colonizing" }
			# The game's own idea of a new colony (game rule is_new_colony; the age is in months).
			if = { limit = { is_under_colonization = no is_capital = no colony_age < 180 check_variable = { which = vote_r_pops value < 1000 } } log = "VOTE;rep_pflag;new_colony" }
			if = { limit = { NOT = { controller = { is_same_value = root } } } log = "VOTE;rep_pflag;occupied_by_enemy" }
			if = { limit = { any_owned_pop_group = { is_pop_category = purge } } log = "VOTE;rep_pflag;purging" }
			every_owned_species = { log = "VOTE;rep_psp;[This.GetName]" }
			every_enslaved_species = { log = "VOTE;rep_pslave;[This.GetName]" }
		}

		every_owned_species = {
			limit = { is_sapient = yes }
			log = "VOTE;rep_species;name=[This.GetName];class=[This.GetClass]"
			vote_report_species_rights = yes
		}

		every_war = {
			log = "VOTE;rep_war;name=[This.GetName];attacker=[This.MainAttacker.GetName];defender=[This.MainDefender.GetName]"
			vote_report_war = yes
		}

		every_owned_fleet = {
			limit = { is_ship_class = shipclass_military is_mobile = yes }
			export_trigger_value_to_variable = { trigger = fleet_power variable = vote_r_fp rounded = yes }
			log = "VOTE;rep_fleet;name=[This.GetName];system=[This.GetStarName];power=[This.vote_r_fp]"
		}

		every_owned_fleet = {
			limit = { is_ship_class = shipclass_transport }
			log = "VOTE;rep_troops;name=[This.GetName];system=[This.GetStarName]"
		}

		# Where the enemy holds something of ours: the systems around it, whose they are and whether we may enter.
		every_owned_planet = {
			limit = { exists = controller NOT = { controller = { is_same_value = root } } }
			solar_system = {
				vote_report_front = yes
			}
		}
		every_system_within_border = {
			limit = {
				exists = starbase
				starbase = { exists = controller controller = { is_at_war_with = root } }
				NOT = { any_system_planet = { exists = owner owner = { is_same_value = root } exists = controller NOT = { controller = { is_same_value = root } } } }
			}
			vote_report_front = yes
		}

		every_owned_leader = {
			limit = { NOT = { has_leader_flag = vote_adviser } }
			log = "VOTE;rep_leader;name=[This.GetName];class=[This.GetClass];level=[This.GetSkill];age=[This.GetAge]"
			if = { limit = { is_councilor = yes } log = "VOTE;rep_lflag;council" }
		}

		every_country = {
			limit = {
				OR = {
					is_country_type = default
					is_country_type = fallen_empire
					is_country_type = awakened_fallen_empire
				}
				NOT = { is_same_value = root }
				has_communications = root
			}
			log = "VOTE;rep_contact;name=[This.GetName];government=[This.GetGovernmentName];species=[This.GetSpeciesName]"
			if = { limit = { is_country_type = fallen_empire } log = "VOTE;rep_cflag;fallen_empire" }
			if = { limit = { is_country_type = awakened_fallen_empire } log = "VOTE;rep_cflag;awakened_fallen_empire" }
%s
			vote_report_contact = yes
		}
		log = "VOTE;rep_end"
	}
}
''' % flag_lines

# What is researched changes little and is long to tell: once a year, or when the DLL asks for it by removing
# the flag (it has just started, or another game was loaded).
event = event.replace('country_event = {\n\tid = vote.4\n', '''country_event = {
	id = vote.8
	hide_window = yes
	is_triggered_only = yes
	immediate = {
		log = "VOTE;rep_tbegin"
%s
		log = "VOTE;rep_tend"
	}
}

country_event = {
	id = vote.4
''' % '\n'.join('\t\tif = { limit = { has_technology = %s } log = "VOTE;rep_tknown;%s" }\n\t\telse_if = { limit = { NOT = { can_research_technology = %s } } log = "VOTE;rep_tnever;%s" }' % (k, k, k, k)
                 for k in technologies if k not in repeatable), 1)
event = event.replace('\t\tlog = "VOTE;rep_begin"', '''		if = {
			limit = { NOT = { has_country_flag = vote_tech_recent } }
			set_timed_country_flag = { flag = vote_tech_recent days = 350 }
			country_event = { id = vote.8 }
		}
		log = "VOTE;rep_begin"''', 1)
assert event.count('vote.8') == 2

for name, texts in pieces.items():
    event = event.replace('vote_report_%s = yes' % name, '# %s\n%s' % (name, '\n'.join(texts)))

# The game drops a log line identical to one it has just written, so every line about an item ends
# with the number of that item.
ITEMS = 'planet|species|war|fleet|troops|front|near|leader|contact|faction|situation|mega|starbase'
event = re.sub(r'(log = "VOTE;rep_(?:%s);)' % ITEMS, r'root = { change_variable = { which = vote_r_n value = 1 } } \1', event)
event = re.sub(r'(log = "VOTE;rep_(?:%s|pdes|pflag|psp|pslave|scit|sliv|sslave|catt|cpow|cflag|fapp|fsup|sbsize|sbflag|wexh|wgoal|nown|nflag|lflag);[^"]*)"' % ITEMS,
               r'\1;n=[Root.vote_r_n]"', event)

old = os.path.join(mod, 'common', 'scripted_effects', 'vote_report_effects.txt')
if os.path.exists(old):
    os.remove(old)
with open(os.path.join(mod, 'events', 'vote_report_events.txt'), 'w', encoding='utf-8', newline='\n') as f:
    f.write(event)
print('techs %d, projects %d, edicts %d, policy options %d, extra resources %d' % (len(technologies), len(special_projects), len(edicts), len(policy_options), len(extra_resources)))
print('designations %d, citizenship %d, living %d, slavery %d, traditions %d, perks %d' % (
    len(designations), len(citizenship), len(living), len(slavery), len(traditions), len(perks)))
