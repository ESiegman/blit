// blit_live.m: what a copy of a file with its calls put in (matlive.hpp)
// says what its lines set to, and what runs that copy, in a MATLAB or an
// Octave of its own (matliverun.hpp). The one text is for both: nothing in
// it is only one's, but where it asks which it is in.
//
//   blit_live('start', FOLDER)        at its start: ready said, its process in FOLDER/pid
//   blit_live('run', NAME, FOLDER, RECORD, CWD, MORE, VARIABLES, PATHS)
//       FOLDER/NAME.m run in a workspace of its own that has VARIABLES' (a
//       MAT-file, "" none), what is said written to RECORD, a line each:
//         a LINE             where it is (matlive_plan's here)
//         v N NAME=VALUE...  what the call N was given, tabs between
//         m N COUNT          how many passes it had in all
//         e LINE MESSAGE     the error it ended with, at the copy's line
//         s LINE             stopped: it took too long
//         d                  it has ended
//   blit_live(N, NAME, VALUE...)      a statement's
//   blit_live(-LINE)                  and before one
//   blit_live('more', N, COUNT...)    after a loop
//
// What it says to blit is on its output, after the byte 1 (as blit_session's
// marks are): R, ready; B NAME, it runs; E NAME, it has ended.
#include "matlive.hpp"

namespace blit {

std::string_view matlive_helper() {
    static constexpr std::string_view kBlitLive = R"M(function blit_live(k, varargin)
%BLIT_LIVE what the lines of a copy of a file set, written down for blit's live values (written by blit).
persistent s count t0
if isnumeric(k)
    if isempty(t0), return; end  % (after its run: a timer's)
    if k < 0
        s.heres = s.heres + 1;
        if s.heres <= 1000, note(s, sprintf('a %d', -k)); end
    else
        c = count(k) + 1;
        count(k) = c;
        if c <= 8
            text = sprintf('v %d ', k);
            for i = 1:2:numel(varargin) - 1
                if i > 1, text = [text char(9)]; end
                text = [text varargin{i} '=' said(varargin{i + 1})];
            end
            note(s, text);
        end
    end
    if toc(t0) > s.limit, error('blit:slow', 'blit: too slow'); end
    return;
end
switch k
    case 'more'
        for i = 1:2:numel(varargin) - 1
            s.total(varargin{i}) = s.total(varargin{i}) + varargin{i + 1};
        end
    case 'start'
        s = struct('octave', exist('OCTAVE_VERSION', 'builtin') ~= 0, 'folder', varargin{1}, 'path', path, 'warnings', warning, 'limit', 0.8, 'record', '', 'heres', 0, 'total', []);
        mlock;  % (what it keeps is not a script's `clear all` to clear)
        set(0, 'DefaultFigureVisible', 'off');
        if s.octave
            more('off');
            pid = getpid();
        else
            pid = feature('getpid');
            % (One figure drawn before anything is run: MATLAB's first takes seconds, all the time a run has.)
            try, f = figure; axes('Parent', f); drawnow; delete(f); catch, end
        end
        f = fopen(fullfile(s.folder, 'pid'), 'w');
        fprintf(f, '%d\n', pid);
        fclose(f);
        tell(s, 'R ');
    case 'run'
        [name, folder, record, cwd, above, variables, paths] = varargin{:};
        s.record = record;
        s.heres = 0;
        s.total = zeros(1, 100000);
        count = zeros(1, 100000);
        fresh(s);
        if ~isempty(paths) && ~s.octave
            try, path(fileread(paths)); catch, end
        end
        addpath(s.folder);
        if ~isempty(above), addpath(above); end
        try
            cd(cwd);
        catch
        end
        addpath(folder);
        rehash;
        err = [];
        tell(s, ['B ' name]);
        t0 = tic;
        try
            here(name, variables);
        catch err
        end
        t0 = [];
        for n = find(s.total > 8)
            note(s, sprintf('m %d %d', n, s.total(n)));
        end
        if ~isempty(err)
            [line, more_] = where(err, name);
            if strcmp(err.identifier, 'blit:slow')
                note(s, sprintf('s %d', line));
            else
                text = strrep(strrep([err.message more_], char(13), ''), char(10), char(31));
                note(s, sprintf('e %d %s', line, text));
            end
        end
        note(s, 'd');
        cd(s.folder);
        path(s.path);
        fresh(s);
        tell(s, ['E ' name]);
    case 'stopped'  % (asked after a Ctrl+C, which ended the run where it was)
        t0 = [];
        cd(s.folder);
        path(s.path);
        fresh(s);
        tell(s, ['E ' varargin{1}]);
end
end

function here(varargin)
% (A workspace with nothing in it but the variables given.)
if exist(varargin{2}, 'file'), load(varargin{2}); end
eval([varargin{1} ';']);
end

function fresh(s)
% Nothing left of the run before: its figures, files, warnings, format and random numbers.
figures = findall(0, 'type', 'figure');
if ~isempty(figures), delete(figures); end
fclose('all');
warning(s.warnings);
format;
if s.octave
    rand('state', 1);
    randn('state', 1);
else
    rng('default');
end
end

function tell(s, text)
fprintf('%s\n', [char(10) char(1) text]);
if s.octave, fflush(stdout); end
end

function note(s, text)
% (Opened anew each time: a script's `fclose all` closes no file of this one's.)
if s.octave
    f = fopen(s.record, 'a');
else
    f = fopen(s.record, 'a', 'n', 'UTF-8');
end
if f < 0, return; end
fprintf(f, '%s\n', text);
fclose(f);
end

function [line, more_] = where(err, name)
% The copy's line an error is from, and the function it was raised in if that is another file's.
line = 0;
more_ = '';
for i = 1:numel(err.stack)
    [folder_, file] = fileparts(err.stack(i).file);
    if strcmp(file, name) || (isempty(file) && strcmp(err.stack(i).name, name))
        line = err.stack(i).line;
        return;
    end
    if isempty(more_) && ~isempty(file) && ~strcmp(file, 'blit_live'), more_ = sprintf(' (%s.m:%d)', file, err.stack(i).line); end
end
more_ = '';
end

function t = said(v)
% A value in a few words: itself where it is short, else its size, its class and its range.
try
    t = words(v);
catch
    t = class(v);
end
t(t == 9 | t == 10 | t == 13) = ' ';
if numel(t) > 200, t = t(1:200); end
end

function t = words(v)
c = class(v);
n = numel(v);
if ischar(v)
    if size(v, 1) == 1 || n == 0
        t = ['''' v ''''];
    else
        t = [dims(v) ' char'];
    end
elseif isa(v, 'function_handle')
    t = func2str(v);
    if t(1) ~= '@', t = ['@' t]; end
elseif issparse(v)
    t = [dims(v) ' sparse, ' sprintf('%d', nnz(v)) ' not zero'];
elseif isnumeric(v) || islogical(v)
    if n == 0
        if isequal(size(v), [0 0]) && strcmp(c, 'double'), t = '[]'; else, t = [dims(v) ' ' c]; end
    elseif n <= 8 && ndims(v) == 2
        t = '';
        for r = 1:size(v, 1)
            if r > 1, t = [t '; ']; end
            for k = 1:size(v, 2)
                if k > 1, t = [t ' ']; end
                t = [t number(v(r, k))];
            end
        end
        if n > 1, t = ['[' t ']']; end
        if ~strcmp(c, 'double') && ~islogical(v), t = [c '(' t ')']; end
    else
        t = [dims(v) ' ' c];
        if islogical(v)
            t = [t sprintf(', %d true', nnz(v))];
        elseif ~isreal(v)
            t = [t ' complex'];
        elseif n <= 5e6
            a = v(:);
            t = [t ' ' number(min(a)) '..' number(max(a))];
            gone = sum(isnan(a));
            if gone, t = [t sprintf(', %d NaN', gone)]; end
        end
    end
elseif isstruct(v)
    f = fieldnames(v);
    t = 'struct';
    if n ~= 1, t = [dims(v) ' struct']; end
    if ~isempty(f), t = [t ' ' strjoin(f', ', ')]; end
elseif iscell(v)
    t = [dims(v) ' cell'];
elseif n == 1 && any(strcmp(c, {'string', 'datetime', 'duration', 'calendarDuration', 'categorical'}))
    t = char(v);
    if strcmp(c, 'string'), t = ['"' t '"']; end
elseif isobject(v) && n == 1
    t = c;
else
    t = [dims(v) ' ' c];
end
end

function t = number(v)
if islogical(v)
    if v, t = 'true'; else, t = 'false'; end
elseif ~isreal(v)
    t = [number(real(v)) sprintf('%+.5gi', double(imag(v)))];
elseif isinteger(v) || (isfinite(v) && v == fix(v) && abs(v) < 1e15)
    t = sprintf('%d', v);
else
    t = sprintf('%.5g', v);
end
end

function t = dims(v)
t = sprintf('%dx', size(v));
t = t(1:end - 1);
end
)M";
    return kBlitLive;
}

}  // namespace blit
