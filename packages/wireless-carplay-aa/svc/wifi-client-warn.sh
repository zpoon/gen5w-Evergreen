#!/system/bin/sh
# Evergreen service wireless.carplay.aa/wifi-client-warn: a pop-up when the head
# unit's Wi-Fi client is on.
#
# Wireless CarPlay and Android Auto run over the head unit's own hotspot. The Wi-Fi
# chip can run the hotspot and a client connection only on one shared channel, so
# with the client on (Settings > Wi-Fi, or NEMESIS Manager's WiFi button) its scans
# and joins can take the hotspot off its channel: owners report CarPlay dropping
# and reconnecting every minute or two. This only warns. It reads one setting
# (wifi_on) and changes nothing. `settings` starts a Java VM each time, so Android is
# only asked when its settings file has been written since the last time, looked at once
# a minute with the shell's own test; every 10 minutes anyway, and every minute as before
# where that file can't be seen. The pop-up can come up to a minute after the client is
# switched on.
#
# Pop-up once after each boot if the client is already on, and each time it is
# switched on. Nothing when the owner chose the client at install
# (LEAFIA-WIFI-CLIENT), or while Android is down (settings gives no answer).
# Output goes to NEMESIS's service log: nemesis log service wireless.carplay.aa/wifi-client-warn
# WIFIWARN_PASSES=N stops after N passes (host sandbox test; unset = forever).

export PATH=/data/nemesis/bin:/sbin:/vendor/bin:/system/sbin:/system/bin:/system/xbin

POLL_S=${WIFIWARN_POLL_S:-60}
DB=${WIFIWARN_DB:-/data/data/com.android.providers.settings/databases/settings.db}
STAMP=${WIFIWARN_STAMP:-/dev/evergreen-wifiwarn}   # when Android was last asked; in memory, gone at a restart
ANYWAY=10    # passes
# part 1's marker for the opt-in Wi-Fi client (comp/1_projection/scripts/common.sh)
OPTIN=/data/nemesis/backup/wireless.projection/wifi_client
MSG="Wi-Fi is on. Wireless CarPlay and Android Auto can drop every minute or two while it is. If that happens, turn Wi-Fi off in the head unit's Wi-Fi settings."

log() {
    echo "$(date) $1"
}

# The head unit's pop-up (automotive-service MiscService) is a plain Android toast
# with a fixed length (LENGTH_LONG, about 3.5 s) and no duration setting. Toasts
# queue and play back to back, so the warning is sent REPEAT times in a row to stay
# on screen longer (3 = about 10 s).
REPEAT=${WIFIWARN_REPEAT:-3}

toast() {
    local _i=0
    while [ "$_i" -lt "$REPEAT" ]; do
        am broadcast -a com.hkmc.intent.action.TOAST -e com.hkmc.intent.extra.TOAST_MESSAGE "$1" --ez com.hkmc.intent.extra.TOAST_POPUPSHOWING true >/dev/null 2>&1 || true
        _i=$((_i + 1))
    done
}

# on / off / empty (no answer: Android down). 1 = on, 2 = on despite airplane
# mode; 0 and 3 are off.
wifi_state() {
    local _v
    _v=$(settings get global wifi_on 2>/dev/null) || return 0
    case "$_v" in
        1|2) echo on ;;
        0|3|null) echo off ;;
    esac
}

# has anything been written to Android's settings since we last asked? Yes too when that
# can't be told, and within the same second
changed() {
    local _f
    [ -f "$DB" ] && [ -f "$STAMP" ] || return 0
    for _f in "$DB" "$DB-wal" "$DB-journal"; do
        [ ! -f "$_f" ] || [ "$STAMP" -nt "$_f" ] || return 0
    done
    return 1
}

log "wifi-client-warn started"
rm -f "$STAMP" 2>/dev/null
SINCE=0      # passes since Android was asked
LAST=""      # last known state; empty until Android answers
PENDING=0    # on seen at boot: warn on the next pass, once the UI is up
while true; do
    # `settings` starts a Java VM: not asked at all while the owner has opted in
    _s=""
    if [ ! -f "$OPTIN" ]; then
        SINCE=$((SINCE + 1))
        if [ -z "$LAST" ] || [ "$SINCE" -ge "$ANYWAY" ] || changed; then
            SINCE=0
            { : > "$STAMP"; } 2>/dev/null    # before asking: a change right after counts
            _s=$(wifi_state)
        else
            _s=$LAST
        fi
    fi
    if [ -n "$_s" ]; then
        if [ "$_s" = on ]; then
            if [ "$PENDING" = 1 ]; then
                log "Wi-Fi client is on: warned"
                toast "$MSG"
                PENDING=0
            elif [ -z "$LAST" ]; then
                PENDING=1            # first answer after boot
            elif [ "$LAST" = off ]; then
                log "Wi-Fi client switched on: warned"
                toast "$MSG"
            fi
        else
            [ "$LAST" = on ] && log "Wi-Fi client switched off"
            PENDING=0
        fi
        LAST=$_s
    fi
    if [ -n "$WIFIWARN_PASSES" ]; then
        WIFIWARN_PASSES=$((WIFIWARN_PASSES - 1))
        [ "$WIFIWARN_PASSES" -le 0 ] && exit 0
    fi
    sleep "$POLL_S"
done
