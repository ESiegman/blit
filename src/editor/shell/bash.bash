# blit's shell integration for bash, read in place of ~/.bashrc
# (--init-file) so that the user's files are not touched: the user's own
# startup files are read as bash would read them (a login shell's, as blit
# starts one), then each prompt, what is typed and each command's output and
# end are marked for blit (OSC 133), and the folder it is in said (OSC 7).
if [ -n "${BLIT_SHELL_LOGIN-}" ]; then
    unset BLIT_SHELL_LOGIN
    [ -r /etc/profile ] && . /etc/profile
    for _blit_f in "$HOME/.bash_profile" "$HOME/.bash_login" "$HOME/.profile"; do
        if [ -r "$_blit_f" ]; then
            . "$_blit_f"
            break
        fi
    done
    unset _blit_f
else
    [ -r "$HOME/.bashrc" ] && . "$HOME/.bashrc"
fi
if [ -z "${_blit_done-}" ]; then
    _blit_done=1
    _blit_ran=
    _blit_ready=
    # (Each simple command runs this first: the first after a prompt is
    # what was typed, starting.)
    _blit_preexec() {
        [ -n "$_blit_ready" ] || return 0
        [ "${BASH_COMMAND-}" = _blit_precmd ] && return 0  # (an empty line: the prompt again, nothing run)
        [ -n "${COMP_LINE-}" ] && return 0
        _blit_ready=
        _blit_ran=1
        printf '\033]133;C\007'
    }
    _blit_precmd() {
        local ret=$?
        if [ -n "${BLIT_VENV-}" ]; then  # (the project's venv, activated: after the startup files, which may set the PATH)
            VIRTUAL_ENV=$BLIT_VENV PATH="$BLIT_VENV/bin:$PATH"
            export VIRTUAL_ENV PATH
            unset BLIT_VENV
        fi
        _blit_ready=
        if [ -n "$_blit_ran" ]; then
            printf '\033]133;D;%s\007' "$ret"
            _blit_ran=
        fi
        local p=${PWD//\%/%25}
        printf '\033]133;A\007\033]7;file://%s%s\007' "${HOSTNAME-}" "${p// /%20}"
        case "$PS1" in
            *'133;B'*) ;;
            *) PS1="$PS1"'\[\033]133;B\007\]' ;;
        esac
        return $ret
    }
    if [[ "$(declare -p PROMPT_COMMAND 2>/dev/null)" == "declare -a"* ]]; then
        PROMPT_COMMAND=(_blit_precmd "${PROMPT_COMMAND[@]}" "_blit_ready=1")
    else
        PROMPT_COMMAND="_blit_precmd${PROMPT_COMMAND:+;$PROMPT_COMMAND}"$'\n_blit_ready=1'
    fi
    if (( BASH_VERSINFO[0] > 4 || (BASH_VERSINFO[0] == 4 && BASH_VERSINFO[1] >= 4) )); then
        # (bash 4.4 on: PS0, printed as a typed command starts (not for an
        # empty line), marks it, and the DEBUG trap is left to the user's
        # own (bash-preexec, atuin, starship). The array's subscript sets
        # _blit_ran in this shell as PS0 is expanded.)
        _blit_ps0=()
        PS0="${PS0-}"'${_blit_ps0[_blit_ran=1]}\033]133;C\007'
    else
        # (An older bash: the DEBUG trap, with the one already set, if any,
        # run after it.)
        _blit_old=
        _blit_chain() { [ $# -ge 3 ] && _blit_old=$3; }
        eval "_blit_chain $(trap -p DEBUG)"
        unset -f _blit_chain
        trap '_blit_preexec'"${_blit_old:+; $_blit_old}" DEBUG
        unset _blit_old
    fi
fi
