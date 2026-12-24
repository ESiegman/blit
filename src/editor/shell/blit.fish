# blit's shell integration for fish, found through XDG_DATA_DIRS (blit's
# folder put first there, and taken out again here) without touching the
# user's files: each prompt, what is typed and each command's output and
# end marked for blit (OSC 133), where fish does not mark them itself (it
# does from 4.0), and the folder it is in said (OSC 7).
if set -q BLIT_FISH_DIR
    set -l kept
    for d in $XDG_DATA_DIRS
        test "$d" = "$BLIT_FISH_DIR"; or set -a kept $d
    end
    if test (count $kept) -gt 0
        set -gx XDG_DATA_DIRS $kept
    else
        set -e XDG_DATA_DIRS
    end
    set -e BLIT_FISH_DIR
end
status is-interactive; or exit 0
set -q __blit_done; and exit 0
set -g __blit_done 1
function __blit_venv --on-event fish_prompt
    # (the project's venv, activated: after config.fish, which may set the PATH)
    functions -e __blit_venv
    if set -q BLIT_VENV
        set -gx VIRTUAL_ENV $BLIT_VENV
        set -gx PATH $BLIT_VENV/bin $PATH
        set -e BLIT_VENV
    end
end
function __blit_cwd --on-event fish_prompt
    printf '\e]7;file://%s%s\a' $hostname (string replace -a ' ' '%20' -- (string replace -a '%' '%25' -- $PWD))
end
if string match -qr '^[0-3]\.' -- $version
    function __blit_postexec --on-event fish_postexec
        printf '\e]133;D;%s\a' $status
    end
    function __blit_preexec --on-event fish_preexec
        printf '\e]133;C;cmdline_url=%s\a' (string escape --style=url -- "$argv[1]" | string join '')
    end
    # (The prompt marked as it is drawn: wrapped at the first prompt, once
    # config.fish has said what the prompt is.)
    function __blit_wrap --on-event fish_prompt
        functions -e __blit_wrap
        functions -q fish_prompt; and functions -c fish_prompt __blit_fish_prompt
        function fish_prompt
            printf '\e]133;A\a'
            functions -q __blit_fish_prompt; and __blit_fish_prompt
            printf '\e]133;B\a'
        end
    end
end
