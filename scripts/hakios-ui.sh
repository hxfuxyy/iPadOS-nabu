#!/bin/bash
# shellcheck disable=SC2034
if [[ $(locale charmap 2>/dev/null) != UTF-8 ]] && locale -a 2>/dev/null | grep -qi '^c\.utf-\?8$'; then
	export LC_CTYPE=C.UTF-8
fi
ui_fancy=0
if [[ -t 1 && -z ${NO_COLOR:-} && ${TERM:-dumb} != dumb ]]; then
	ui_fancy=1
fi
if ((ui_fancy)); then
	c_reset=$'\e[0m' c_bold=$'\e[1m' c_dim=$'\e[2m'
	c_red=$'\e[31m' c_green=$'\e[32m' c_yellow=$'\e[33m' c_blue=$'\e[34m' c_cyan=$'\e[36m' c_white=$'\e[97m'
	c_g1=$'\e[38;5;51m' c_g2=$'\e[38;5;45m' c_g3=$'\e[38;5;39m' c_g4=$'\e[38;5;33m' c_g5=$'\e[38;5;63m' c_g6=$'\e[38;5;99m'
	i_ok="✔" i_fail="✖" i_warn="!" i_dot="•" i_arrow="➜"
	b_h=─ b_v=│ b_tl=╭ b_tr=╮ b_bl=╰ b_br=╯ b_full=█ b_empty=░
else
	c_reset='' c_bold='' c_dim='' c_red='' c_green='' c_yellow='' c_blue='' c_cyan='' c_white=''
	c_g1='' c_g2='' c_g3='' c_g4='' c_g5='' c_g6=''
	i_ok="ok" i_fail="FAIL" i_warn="warn" i_dot="-" i_arrow=">"
	b_h=- b_v='|' b_tl=+ b_tr=+ b_bl=+ b_br=+ b_full='#' b_empty=.
fi
ui_step_no=0
ui_step_total=0
ui_started=$SECONDS
ui_warnings=0

ui_cols() {
	local n
	n=$(tput cols 2>/dev/null || echo 80)
	((n > 120)) && n=120
	((n < 60)) && n=60
	printf '%s' "$n"
}

ui_repeat() {
	local n=$1 ch=$2 out=
	while ((n-- > 0)); do out+=$ch; done
	printf '%s' "$out"
}

ui_pad() {
	local text=$1 width=$2
	if ((${#text} > width)); then text=${text:0:$((width - 1))}…; fi
	printf '%s%*s' "$text" "$((width - ${#text}))" ''
}

ui_time() {
	local s=$1
	if ((s >= 3600)); then
		printf '%d:%02d:%02d' $((s / 3600)) $((s % 3600 / 60)) $((s % 60))
	else
		printf '%02d:%02d' $((s / 60)) $((s % 60))
	fi
}

ui_bytes() {
	awk -v b="$1" 'BEGIN { split("B KiB MiB GiB TiB", u); i = 1; while (b >= 1024 && i < 5) { b /= 1024; i++ } printf (i == 1 ? "%d %s" : "%.1f %s"), b, u[i] }'
}

ui_banner() {
	local lines=(
		'   _ ____            _  ___  ____    ____  _____ '
		'  (_)  _ \ __ _  __| |/ _ \/ ___|  |___ \|___  |'
		'  | | |_) / _` |/ _` | | | \___ \    __) |  / / '
		'  | |  __/ (_| | (_| | |_| |___) |  / __/  / /  '
		'  |_|_|   \__,_|\__,_|\___/|____/  |_____|/_/   '
	)
	local colours=("$c_g1" "$c_g2" "$c_g3" "$c_g4" "$c_g5") i
	printf '\n'
	for i in "${!lines[@]}"; do
		printf '%s%s%s%s\n' "$c_bold" "${colours[$i]}" "${lines[$i]}" "$c_reset"
	done
	printf '\n  %s%sfor Xiaomi Pad 5%s %s(nabu, Snapdragon 860)%s\n' "$c_bold" "$c_white" "$c_reset" "$c_dim" "$c_reset"
	printf '  %sHakiOS · iPadOS 27.2 (24B119) built on your own machine%s\n\n' "$c_dim" "$c_reset"
}

ui_section() {
	local cols title=$1
	cols=$(ui_cols)
	printf '\n%s%s%s %s%s\n' "$c_bold" "$c_g3" "━━" "$title" "$c_reset"
	printf '%s%s%s\n' "$c_dim" "$(ui_repeat "$((cols - 2))" "$b_h")" "$c_reset"
}

ui_step() {
	ui_step_no=$((ui_step_no + 1))
	printf '\n%s%s[%d/%d]%s %s%s%s\n' "$c_bold" "$c_g2" "$ui_step_no" "$ui_step_total" "$c_reset" "$c_bold" "$1" "$c_reset"
}

ui_check() {
	local state=$1 label=$2 detail=${3:-} icon colour
	case "$state" in
		ok) icon=$i_ok colour=$c_green ;;
		warn) icon=$i_warn colour=$c_yellow; ui_warnings=$((ui_warnings + 1)) ;;
		fail) icon=$i_fail colour=$c_red ;;
		*) icon=$i_dot colour=$c_dim ;;
	esac
	printf '  %s%s%s %s %s%s%s\n' "$colour" "$icon" "$c_reset" "$(ui_pad "$label" 20)" "$c_dim" "$detail" "$c_reset"
}

ui_info() { printf '  %s%s%s %s\n' "$c_cyan" "$i_arrow" "$c_reset" "$*"; }
ui_warn() { ui_warnings=$((ui_warnings + 1)); printf '  %s%s %s%s\n' "$c_yellow" "$i_warn" "$*" "$c_reset" >&2; }
ui_die() { printf '\n  %s%s%s %s%s%s\n\n' "$c_red" "$i_fail" "$c_reset" "$c_bold" "$*" "$c_reset" >&2; exit 1; }

ui_bar() {
	local pct=$1 width=$2 filled empty
	if ((pct < 0)); then
		local span=$((width - 4)) pos tick
		tick=$(date +%s%1N 2>/dev/null || echo "$SECONDS")
		pos=$((tick % (span * 2)))
		((pos >= span)) && pos=$((span * 2 - pos - 1))
		printf '%s' "$c_dim"
		ui_repeat "$pos" "$b_empty"
		printf '%s%s%s' "$c_g3" "$(ui_repeat 4 "$b_full")" "$c_dim"
		ui_repeat "$((span - pos))" "$b_empty"
		printf '%s' "$c_reset"
		return
	fi
	((pct > 100)) && pct=100
	filled=$((pct * width / 100))
	empty=$((width - filled))
	printf '%s' "$c_g2"
	ui_repeat "$filled" "$b_full"
	printf '%s' "$c_dim"
	ui_repeat "$empty" "$b_empty"
	printf '%s' "$c_reset"
}

ui_run() {
	local title=$1 log=$2 progress=$3
	shift 3
	local start=$SECONDS pid status=0 frame=0 pct cols width tail_line expect
	local frames=(⠋ ⠙ ⠹ ⠸ ⠼ ⠴ ⠦ ⠧ ⠇ ⠏)
	mkdir -p "$(dirname "$log")"
	: > "$log"
	if ((!ui_fancy)); then
		printf '  %s %s (log: %s)\n' "$i_dot" "$title" "$log"
		"$@" >> "$log" 2>&1 || status=$?
		if ((status)); then
			tail -n 25 "$log" >&2
			ui_die "$title failed (exit $status); full log: $log"
		fi
		printf '  %s %s (%s)\n' "$i_ok" "$title" "$(ui_time $((SECONDS - start)))"
		return 0
	fi
	"$@" >> "$log" 2>&1 &
	pid=$!
	printf '\e[?25l'
	trap 'printf "\e[?25h"' RETURN
	while kill -0 "$pid" 2>/dev/null; do
		cols=$(ui_cols)
		width=$((cols / 4))
		pct=-1
		if [[ $progress == lines:* ]]; then
			expect=${progress#lines:}
			((expect > 0)) && pct=$(( $(wc -l < "$log") * 100 / expect ))
			((pct > 99)) && pct=99
			((pct < 1)) && pct=-1
		elif [[ -n $progress ]]; then
			pct=$("$progress" "$log" 2>/dev/null || echo -1)
		fi
		tail_line=$(tail -c 2048 "$log" 2>/dev/null | tr '\r\b' '\n\n' | sed 's/\x1b\[[0-9;?]*[A-Za-z]//g' | tr -d '\000-\011\013-\037\177' | grep -v '^[[:space:]]*$' | tail -n 1 || true)
		tail_line=$(ui_pad "$tail_line" $((cols - width - 42 > 10 ? cols - width - 42 : 10)))
		printf '\r\e[2K  %s%s%s %-18.18s ' "$c_g2" "${frames[frame % 10]}" "$c_reset" "$title"
		ui_bar "$pct" "$width"
		if ((pct >= 0)); then printf ' %3d%%' "$pct"; else printf '     '; fi
		printf ' %s%s%s %s%s%s' "$c_dim" "$(ui_time $((SECONDS - start)))" "$c_reset" "$c_dim" "$tail_line" "$c_reset"
		frame=$((frame + 1))
		sleep 0.2
	done
	wait "$pid" || status=$?
	printf '\r\e[2K'
	if ((status)); then
		printf '  %s%s%s %s %sfailed after %s%s\n' "$c_red" "$i_fail" "$c_reset" "$title" "$c_dim" "$(ui_time $((SECONDS - start)))" "$c_reset"
		printf '%s' "$c_dim"
		tail -n 25 "$log" | sed "s/^/    $b_v /"
		printf '%s' "$c_reset"
		ui_die "$title failed (exit $status); full log: $log"
	fi
	printf '  %s%s%s %-18s ' "$c_green" "$i_ok" "$c_reset" "$title"
	ui_bar 100 "$(( $(ui_cols) / 4 ))"
	printf ' %s%s%s\n' "$c_dim" "$(ui_time $((SECONDS - start)))" "$c_reset"
}

ui_can_ask() {
	[[ -r /dev/tty && -w /dev/tty ]] && { : < /dev/tty; } 2>/dev/null
}

ui_choose() {
	local question=$1 default=$2 answer i
	shift 2
	printf '\n  %s%s%s\n' "$c_bold" "$question" "$c_reset" >/dev/tty
	i=1
	for option in "$@"; do
		if [[ $option == '-'* ]]; then
			printf '    %s%d) %s%s\n' "$c_dim" "$i" "${option#-}" "$c_reset" >/dev/tty
		else
			printf '    %s%d)%s %s\n' "$c_g2" "$i" "$c_reset" "$option" >/dev/tty
		fi
		i=$((i + 1))
	done
	while :; do
		printf '  %s?%s Choose [%d]: ' "$c_cyan" "$c_reset" "$default" >/dev/tty
		read -r answer </dev/tty || answer=
		[[ -z $answer ]] && answer=$default
		if [[ $answer =~ ^[0-9]+$ ]] && ((answer >= 1 && answer <= $#)); then
			if [[ ${!answer} == '-'* ]]; then
				printf '    %sthat option is not available%s\n' "$c_yellow" "$c_reset" >/dev/tty
				continue
			fi
			ui_choice=$answer
			return 0
		fi
		printf '    %stype a number from 1 to %d%s\n' "$c_yellow" "$#" "$c_reset" >/dev/tty
	done
}

ui_ask_number() {
	local question=$1 default=$2 low=$3 high=$4 answer
	while :; do
		printf '  %s?%s %s (%d-%d) [%d]: ' "$c_cyan" "$c_reset" "$question" "$low" "$high" "$default" >/dev/tty
		read -r answer </dev/tty || answer=
		[[ -z $answer ]] && answer=$default
		if [[ $answer =~ ^[0-9]+$ ]] && ((answer >= low && answer <= high)); then
			ui_number=$answer
			return 0
		fi
		printf '    %stype a whole number from %d to %d%s\n' "$c_yellow" "$low" "$high" "$c_reset" >/dev/tty
	done
}

ui_ask_yes() {
	local answer
	printf '  %s?%s %s [Y/n]: ' "$c_cyan" "$c_reset" "$1" >/dev/tty
	read -r answer </dev/tty || answer=
	[[ -z $answer || $answer == [yYтТ]* ]]
}

ui_log_percent() {
	local value
	value=$(tail -c 4096 "$1" 2>/dev/null | tr '\r' '\n' | grep -oE '[0-9]{1,3}(\.[0-9])?%' | tail -n 1 | cut -d. -f1 | tr -d '%' || true)
	[[ -n $value ]] && printf '%s' "$value" || printf -- '-1'
}

ui_summary() {
	local title=$1
	shift
	local cols inner line edge frame
	cols=$(ui_cols)
	inner=$((cols - 6))
	edge=$(ui_repeat "$((cols - 4))" "$b_h")
	frame=$c_bold$c_g3
	printf '\n%s%s%s%s%s\n' "$frame" "$b_tl" "$edge" "$b_tr" "$c_reset"
	printf '%s%s%s %s%s%s %s%s%s\n' "$frame" "$b_v" "$c_reset" "$c_bold" "$(ui_pad "$title" "$inner")" "$c_reset" "$frame" "$b_v" "$c_reset"
	for line in "$@"; do
		printf '%s%s%s %s %s%s%s\n' "$frame" "$b_v" "$c_reset" "$(ui_pad "$line" "$inner")" "$frame" "$b_v" "$c_reset"
	done
	printf '%s%s%s%s%s\n' "$frame" "$b_bl" "$edge" "$b_br" "$c_reset"
}
