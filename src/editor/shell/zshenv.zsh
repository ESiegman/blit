# blit's shell integration for zsh: what a terminal tab of blit's runs
# first, as ZDOTDIR/.zshenv, without touching the user's files. It puts
# ZDOTDIR back as it was and reads the user's own .zshenv (so .zprofile,
# .zshrc and .zlogin are the user's own, read as always), then, for an
# interactive shell, marks each prompt, what is typed and each command's
# output and end for blit (OSC 133), and says the folder it is in (OSC 7).
if [[ -n "${BLIT_ZDOTDIR+x}" ]]; then
    'builtin' 'export' ZDOTDIR="$BLIT_ZDOTDIR"
    'builtin' 'unset' 'BLIT_ZDOTDIR'
else
    'builtin' 'unset' 'ZDOTDIR'
fi
{
    'builtin' 'typeset' _blit_file="${ZDOTDIR-$HOME}/.zshenv"
    [[ ! -r "$_blit_file" ]] || 'builtin' 'source' '--' "$_blit_file"
} always {
    'builtin' 'unset' '_blit_file'
    if [[ -o 'interactive' && -z "${_blit_done-}" ]]; then
        'builtin' 'typeset' -g _blit_done=1
        'builtin' 'typeset' -gi _blit_ran=0
        _blit_precmd() {
            'builtin' 'local' ret=$?
            if [[ -n "${BLIT_VENV-}" ]]; then  # (the project's venv, activated: after .zprofile, which may set the PATH)
                'builtin' 'export' VIRTUAL_ENV="$BLIT_VENV" PATH="$BLIT_VENV/bin:$PATH"
                'builtin' 'unset' 'BLIT_VENV'
            fi
            if (( _blit_ran )); then
                'builtin' 'printf' '\e]133;D;%s\a' "$ret"
                _blit_ran=0
            fi
            'builtin' 'printf' '\e]133;A\a\e]7;file://%s%s\a' "${HOST-}" "${${PWD//\%/%25}// /%20}"
        }
        # (Last of the hooks before a prompt: the end of what is typed
        # marked at the end of the prompt, whatever a theme made it.)
        _blit_prompt() {
            [[ "$PS1" == *$'\e]133;B'* ]] || PS1="$PS1"$'%{\e]133;B\a%}'
        }
        _blit_preexec() {
            _blit_ran=1
            'builtin' 'printf' '\e]133;C\a'
        }
        # (Hooks added later, a theme's among them, go after: put back in
        # place before each prompt, ours first and last.)
        _blit_order() {
            precmd_functions=(_blit_precmd ${precmd_functions:#(_blit_precmd|_blit_prompt|_blit_order)} _blit_prompt _blit_order)
        }
        'builtin' 'typeset' -ga precmd_functions preexec_functions
        precmd_functions=(_blit_precmd $precmd_functions _blit_prompt _blit_order)
        preexec_functions+=(_blit_preexec)
    fi
}
