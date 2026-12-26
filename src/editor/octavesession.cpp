#include "octavesession.hpp"

#include "fsio.hpp"
#include "matlabsession.hpp"

namespace blit {

namespace {

constexpr const char* kRun = R"M(function blit_run()
%BLIT_RUN A run's statement, as matlab -batch runs one (written by blit).
% BLIT_STATEMENT's, in the base workspace: an error said with the functions
% it was in, and its status 1.
statement = getenv('BLIT_STATEMENT');
unsetenv('BLIT_STATEMENT');
blit_prepare('');  % (the figures' window, the live figures' drawnow and pause)
try
    % (A folder gone to first: the script it names is looked for there.)
    [a, b, ~, ~, tok] = regexp(statement, '^\s*cd\s*\(\s*''((?:[^'']|'''')*)''\s*\)\s*[;,]?', 'once');
    if ~isempty(a)
        cd(strrep(tok{1}, '''''', ''''));
        statement = statement(b + 1:end);
    end
    blit_prepare(statement);
    evalin('base', statement);
catch err
    blit_figures('failed');
    fprintf(2, '%s', blit_prepare(err));
    exit(1);
end
end
)M";

constexpr const char* kPrepare = R"M(function varargout = blit_prepare(what)
%BLIT_PREPARE What a script needs before Octave runs it (written by blit).
% blit_prepare(CODE): the functions written after a script's code, in CODE
% or in a script it names, are made first, as MATLAB has them there from
% the start; an installed package that has a function they call is loaded.
% blit_prepare(ERR): what an error says, with the functions it was in; and
% those with their files ("LINE NAME|FILE" each).
persistent seen made
if isempty(seen)
    seen = struct();
    made = struct();
end
if ~ischar(what)
    [text, places] = report(what, made);
    varargout = {text, places};
    return
end
if isempty(what)
    warning('off', 'Octave:gnuplot-graphics');
    try
        set(0, 'DefaultFigureVisible', 'off');
    catch
    end
    live = fullfile(fileparts(mfilename('fullpath')), 'live');
    w = warning('off', 'Octave:shadowed-function');
    addpath(live);
    warning(w);
    return
end
[seen, made] = functions_of(what, '', made, seen);
[seen, made] = look(what, seen, made, 0);
end

% Each name in the code: a script or function of the user's looked into,
% and one Octave says an installed package has, that package loaded.
function [seen, made] = look(code, seen, made, depth)
names = unique(regexp(regexprep(code, '%[^\n]*', ''), '(?<![\w.])[A-Za-z]\w*', 'match'));
own = OCTAVE_HOME();
for k = 1:numel(names)
    n = names{k};
    if isfield(seen, n) || iskeyword(n) || numel(n) > 60 || strncmp(n, 'blit_', 5)
        continue
    end
    seen.(n) = true;
    file = file_in_loadpath([n '.m']);  % (not which or exist, which read it: one with a syntax error would be said here)
    if ~isempty(file)
        if strncmp(file, own, numel(own)) || depth > 20
            continue
        end
        text = fileread(file);
        [seen, made] = functions_of(text, file, made, seen);
        [seen, made] = look(text, seen, made, depth + 1);
    elseif exist(n) == 0
        try
            said = __unimplemented__(n);
            pack = regexp(said, 'pkg load (\w[\w-]*)', 'tokens', 'once');
            if ~isempty(pack)
                pkg('load', pack{1});
                printf('(Octave''s %s package loaded, for %s)\n', pack{1}, n);
            end
        catch
        end
    end
end
end

% A script's functions, written after its code: made now, and the line of the
% file each starts at kept, which Octave counts its lines from.
function [seen, made] = functions_of(text, file, made, seen)
code = regexprep(text, '%\{\s*\n.*?\n\s*%\}', '');
first = regexp(code, '^\s*(?:%[^\n]*\n\s*|\n\s*)*(\w+)', 'tokens', 'once');
if isempty(first) || any(strcmp(first{1}, {'function', 'classdef'}))
    if ~isempty(file) || isempty(first)
        return
    end
end
at = regexp(text, '^[ \t]*function\>', 'lineanchors');
if isempty(at)
    return
end
eval(text(at(1):end));
[found, starts] = regexp(text, '^[ \t]*function\s+(?:[^=\n(]*=\s*)?([A-Za-z]\w*)', 'tokens', 'start', 'lineanchors');
for k = 1:numel(found)
    made.(found{k}{1}) = {file, sum(text(1:starts(k) - 1) == "\n")};
    seen.(found{k}{1}) = true;
end
end

function [out, places] = report(err, made)
places = {};
out = sprintf('error: %s\n', err.message);
frames = '';
for k = 1:numel(err.stack)
    f = err.stack(k);
    if strncmp(f.name, 'blit_', 5) || strcmp(f.name, 'evalin') || f.line < 1
        continue
    end
    name = f.name;
    line = f.line;
    file = f.file;
    if isfield(made, name)
        line = line + made.(name){2};
        file = made.(name){1};
        [~, script] = fileparts(made.(name){1});
        if ~isempty(script)
            name = [script '>' name];
        end
    end
    frames = [frames sprintf('    %s at line %d column %d\n', name, line, max(f.column, 1))];
    places{end + 1} = sprintf('%d %s|%s', line, name, file);
end
if ~isempty(frames)
    out = [out sprintf('error: called from\n') frames];
end
end
)M";

constexpr const char* kSession = R"M(function varargout = blit_session(varargin)
%BLIT_SESSION blit's Octave, kept at its prompt for blit's console (written by blit).
out = '';  % (given only where it is asked for: no ans in the workspace)
s = getappdata(0, 'blit_session');
switch varargin{1}
    case 'start'
        s = struct('folder', varargin{2}, 'owner', varargin{3}, 'path', path(), 'id', '', 'marks', {{}}, 'under', {{}});
        blit_prepare('');
        PS1('>> ');
        PS2('');
        more('off');
        setappdata(0, 'blit_session', s);
        part = fullfile(s.folder, 'ready.part');
        fid = fopen(part, 'w');
        fprintf(fid, '%d\n', getpid());
        fclose(fid);
        rename(part, fullfile(s.folder, 'ready'));
    case 'eval'
        if numel(dbstack()) < 2  % (at >>: nothing is under it)
            s.under = {};
        elseif ~isempty(s.id)  % (stopped in the debugger: what it stopped goes on after this)
            s.under(end + 1, :) = {s.id, s.marks};
        end
        s.id = varargin{2};
        s.marks = figure_marks();
        setappdata(0, 'blit_session', s);
        fprintf('\001B%s\n', s.id);
        file = fullfile(s.folder, [s.id '.m']);
        out = fileread(file);
        delete(file);
        blit_prepare(regexprep(out, '^%blit-function ', '', 'lineanchors'));  % (the script's own functions)
    case 'done'
        status = 0;
        if ~isnumeric(varargin{2})
            status = 1;
            [text, places] = blit_prepare(varargin{2});
            for k = 1:numel(places)
                fprintf('\001P%s %s\n', s.id, places{k});
            end
            fprintf('\001X%s\n%s\n', s.id, text);
        end
        id = s.id;
        export_figures(s, id, s.marks, 'F');
        s.id = '';
        if ~isempty(s.under)
            s.id = s.under{end, 1};
            s.marks = s.under{end, 2};
            s.under(end, :) = [];
        end
        setappdata(0, 'blit_session', s);
        fprintf('\001E%s %d\n', id, status);
    case 'live'  % (from drawnow and pause, while a command runs)
        if ~isempty(s) && ~isempty(s.id)
            s.marks = export_figures(s, s.id, s.marks, 'L');
            setappdata(0, 'blit_session', s);
        end
    case 'ask'
        id = varargin{2};
        what = varargin{3};
        args = varargin(4:end);
        fprintf('\001B%s\n', id);
        status = 0;
        try
            here = struct('names', {{}}, 'values', {{}});
            if strcmp(what, 'complete')  % (WORD: the names there are; what WORD's own names are looked for in)
                here.names = evalin('caller', 'who');
                base = strtok(args{1}, '.');
                if any(args{1} == '.') && any(strcmp(here.names, base))
                    here.values = {evalin('caller', base)};
                end
            elseif any(strcmp(what, {'vars', 'value', 'children', 'copy', 'filters'}))
                if any(strcmp(what, {'vars', 'filters'}))
                    names = evalin('caller', 'who');
                    here.names = names(~strncmp(names, 'blit_', 5));
                elseif strcmp(what, 'copy')
                    all_ = evalin('caller', 'whos');  % (FILE, PATHS, NAMES...: those there are, none over 64 MB)
                    small = {};
                    for k = 1:numel(all_)
                        if all_(k).bytes <= 64e6
                            small{end + 1} = all_(k).name;
                        end
                    end
                    wanted = args(3:end);
                    here.names = wanted(ismember(wanted, small));
                else
                    here.names = args(1);
                end
                here.values = cell(size(here.names));
                for k = 1:numel(here.names)
                    here.values{k} = evalin('caller', here.names{k});
                end
            end
            ask(s, id, what, args, here);
        catch err
            status = 1;
            fprintf('\001X%s\n%s\n', id, err.message);
        end
        fprintf('\001E%s %d\n', id, status);
    case {'dbstop', 'dbclear'}  % (FILE, and for a stop its LINE and a condition or '': Octave names a file by its function's name)
        [folder, name] = fileparts(varargin{2});
        if ~strcmp(folder, pwd()) && ~any(strcmp(folder, strsplit(path(), pathsep())))
            addpath(folder);
        end
        % (A file read in the second it was written is read again at the next
        % prompt, as it may have changed since, and its stops are gone.)
        st = stat(varargin{2});
        while ~isempty(st) && time() >= st.mtime && time() < floor(st.mtime) + 1.1
            builtin('pause', 0.05);
        end
        if strcmp(varargin{1}, 'dbclear')
            try
                dbclear(name);
            catch
            end
            clear('-f', name);
        elseif isempty(varargin{4})
            dbstop(name, varargin{3});
        else
            dbstop(name, varargin{3}, 'if', varargin{4});
        end
    case 'hit'
        hits = getappdata(0, 'blit_hits');
        if isempty(hits)
            hits = containers.Map();
        end
        n = 1;
        if isKey(hits, varargin{2})
            n = hits(varargin{2}) + 1;
        end
        hits(varargin{2}) = n;
        setappdata(0, 'blit_hits', hits);
        out = n >= varargin{3};
    case 'log'
        msg = varargin{2};
        text = '';
        while true
            [a, b] = regexp(msg, '\{[^{}]*\}', 'once');
            if isempty(a)
                break
            end
            try
                v = evalin('caller', msg(a + 1:b - 1));
                if (isnumeric(v) || islogical(v)) && isscalar(v)
                    v = num2str(v);
                elseif ~ischar(v)
                    v = strtrim(evalc('disp(v)'));
                end
            catch err
                v = ['<' err.message '>'];
            end
            text = [text msg(1:a - 1) v];
            msg = msg(b + 1:end);
        end
        fprintf('%s\n', [text msg]);
        out = false;
end
if nargout > 0
    varargout{1} = out;
end
end

% The names that go on from what is typed: a variable's, or whatever Octave
% itself completes; a field's of the struct or object before the last point.
function found = completions(typed, here)
found = {};
parts = strsplit(typed, '.');
last = parts{end};
if ~isempty(here.values)
    v = here.values{1};
    for k = 2:numel(parts) - 1
        if ~(isscalar(v) && (isstruct(v) || isobject(v)))
            return
        end
        v = v.(parts{k});
    end
    if isstruct(v)
        found = fieldnames(v);
    elseif isobject(v)
        found = properties(v);
    end
elseif numel(parts) == 1
    found = [reshape(here.names, 1, []), reshape(cellstr(completion_matches(typed)), 1, [])];
end
found = unique(reshape(found, 1, []));
keep = cellfun(@isvarname, found) & ~strncmp(found, 'blit_', 5) & ~strncmp(found, '__', 2);
if ~isempty(last)
    keep = keep & strncmp(found, last, numel(last));
end
found = found(keep);
found = found(1:min(end, 1000));
end

function ask(s, id, what, args, here)
answer = fullfile(s.folder, [id '.json']);
switch what
    case 'vars'
        rows = cell(1, numel(here.names));
        for k = 1:numel(here.names)
            v = here.values{k};
            r = struct('name', here.names{k}, 'size', size_text(v), 'class', class(v), 'min', '', 'max', '', 'mean', '', 'value', glance(v));
            if (isnumeric(v) || islogical(v)) && ~isempty(v) && isreal(v) && numel(v) <= 5e7
                d = double(full(v(:)));
                r.min = num2str(min(d), 6);
                r.max = num2str(max(d), 6);
                r.mean = num2str(mean(d(~isnan(d))), 6);
            end
            rows{k} = r;
        end
        write_text(answer, list_json(rows));
    case 'complete'
        write_text(answer, jsonencode(completions(args{1}, here)));
    case 'copy'
        S = struct();
        for k = 1:numel(here.names)
            S.(here.names{k}) = here.values{k};
        end
        if exist(args{1}, 'file')
            delete(args{1});
        end
        if ~isempty(here.names)
            save('-v7', args{1}, '-struct', 'S');
        end
        write_text(args{2}, '');  % (its own folders are no other program's)
        write_text(answer, jsonencode(here.names));
    case 'filters'
        rows = {};
        for k = 1:numel(here.names)
            try
                r = filter_of(here.values{k});
            catch
                r = [];
            end
            if ~isempty(r)
                r.name = here.names{k};
                rows{end + 1} = r;
            end
        end
        if all(ismember({'z', 'p', 'k'}, here.names))
            pick = @(n) here.values{strcmp(here.names, n)};
            r = zpk_of(pick('z'), pick('p'), pick('k'));
            if ~isempty(r)
                r.name = 'zpk';
                rows{end + 1} = r;
            end
        end
        write_text(answer, list_json(rows));
    case 'value'
        v = here.values{1};
        if numel(args) > 1 && ~isempty(args{2})
            parts = strsplit(args{2}, ',');
            subs = cell(1, numel(parts));
            for k = 1:numel(parts)
                p = strtrim(parts{k});
                if strcmp(p, ':')
                    subs{k} = ':';
                else
                    subs{k} = str2num(p);
                end
            end
            v = v(subs{:});
        end
        name = matlab.lang.makeValidName(args{1});
        folder = fullfile(s.folder, 'values', id);
        mkdir(folder);
        S.(name) = plain(v, 0);
        file = fullfile(folder, [name '.mat']);
        save('-v7', file, '-struct', 'S');
        write_text(answer, jsonencode(struct('path', file, 'size', size_text(v), 'class', class(here.values{1}), 'dims', size(here.values{1}))));
    case 'children'
        v = here.values{1};
        e = args{1};
        rows = {};
        if isstruct(v) && isscalar(v)
            f = fieldnames(v);
            for k = 1:numel(f)
                rows{end + 1} = kid(f{k}, [e '.' f{k}], v.(f{k}));
            end
        elseif isstruct(v)
            for k = 1:min(numel(v), 100)
                rows{end + 1} = kid(sprintf('(%d)', k), sprintf('%s(%d)', e, k), v(k));
            end
        elseif iscell(v)
            for k = 1:min(numel(v), 100)
                rows{end + 1} = kid(sprintf('{%d}', k), sprintf('%s{%d}', e, k), v{k});
            end
        end
        write_text(answer, list_json(rows));
    case 'stack'
        st = dbstack('-completenames');
        frames = {};
        for k = 1:numel(st)
            if strncmp(st(k).name, 'blit_', 5) || ~isempty(strfind(st(k).file, 'blit_session.m')) || st(k).line < 1
                continue
            end
            frames{end + 1} = struct('name', st(k).name, 'file', st(k).file, 'line', st(k).line);
        end
        write_text(answer, sprintf('{"frames":%s,"current":1}', list_json(frames)));  % (the frame chosen with dbup is not known here)
    case 'path'
        write_text(answer, sprintf('{"path":%s,"initial":%s,"pwd":%s}', list_json(strsplit(path(), pathsep())), list_json(strsplit(s.path, pathsep())), jsonencode(pwd())));
    case 'breaks'
        [~, name] = fileparts(args{1});
        b = dbstatus(name);
        lines = [];
        for k = 1:numel(b)
            lines = [lines, reshape(b(k).line, 1, [])];
        end
        write_text(answer, sprintf('{"lines":%s}', list_json(num2cell(unique(lines)))));
    case 'shadows'
        files = m_files(args{1}, 0);
        rows = {};
        for k = 1:numel(files)
            [~, n] = fileparts(files{k});
            others = file_in_loadpath([n '.m'], 'all');
            if ischar(others)
                others = cellstr(others);
            end
            if isempty(others)
                others = {};
            end
            others = others(~strncmp(others, args{1}, numel(args{1})));
            if exist(n, 'builtin') == 5
                others{end + 1} = ['built-in (' n ')'];
            end
            if ~isempty(others)
                rows{end + 1} = struct('name', n, 'file', files{k}, 'shadows', {others(:)'});
            end
        end
        write_text(answer, list_json(rows));
    case 'figures'
        figs = figures_now();
        for k = 1:numel(figs)
            f = figs(k);
            name = getappdata(f, 'blit_name');
            if isempty(name)
                continue
            end
            in = fullfile(getappdata(f, 'blit_folder'), [name '.in']);
            if exist(in, 'file') ~= 2
                continue
            end
            said = strsplit(fileread(in), "\n");
            from = getappdata(f, 'blit_in');
            if isempty(from)
                from = 0;
            end
            setappdata(f, 'blit_in', numel(said) - 1);
            ax = blit_picture(f);
            gone = false;
            for j = from + 1:numel(said)
                w = strsplit(strtrim(said{j}));
                if strcmp(w{1}, 'lim') && numel(w) == 6
                    i = str2double(w{2}) + 1;
                    if i >= 1 && i <= numel(ax)
                        set(ax(i), 'xlim', [str2double(w{3}) str2double(w{4})], 'ylim', [str2double(w{5}) str2double(w{6})]);
                    end
                elseif strcmp(w{1}, 'home')
                    home = getappdata(f, 'blit_home');
                    for i = 1:min(numel(ax), size(home, 1))
                        set(ax(i), 'xlim', home(i, 1:2), 'ylim', home(i, 3:4));
                    end
                elseif strcmp(w{1}, 'close')
                    close(f);
                    gone = true;
                    break
                end
            end
            if ~gone
                export_one(s, f);
            end
        end
        write_text(answer, '[]');
    case 'export'
        f = [];
        figs = figures_now();
        for k = 1:numel(figs)
            if strcmp(getappdata(figs(k), 'blit_name'), args{1}) || (strcmp(args{1}, 'gcf') && figs(k) == get(0, 'currentfigure'))
                f = figs(k);
            end
        end
        if isempty(f)
            error('That figure is not open in this Octave any more');
        end
        size_in = [str2double(args{4}) str2double(args{5})] / str2double(args{6});
        set(f, 'paperunits', 'inches', 'paperpositionmode', 'manual', 'papersize', size_in, 'paperposition', [0 0 size_in]);
        print(f, args{2}, ['-d' args{3}], sprintf('-r%d', round(str2double(args{6}))));
        write_text(answer, jsonencode(struct('path', args{2})));
    case 'publish'
        p = publish(args{1}, 'format', args{2}, 'outputDir', args{3});
        if isempty(p)
            [~, n] = fileparts(args{1});
            p = fullfile(args{3}, [n '.' args{2}]);
        end
        write_text(answer, jsonencode(struct('path', p)));
    otherwise
        error('Octave cannot do this: it needs MATLAB (%s)', what);
end
end

% A variable that is a filter, or numbers that could be part of one, as
% matlabsession.cpp's filter_of says it (filterread.hpp reads it): plain
% numbers, a struct, or a system of the control package.
function r = filter_of(v)
r = [];
say = @(x) strtrim(sprintf('%.17g ', double(full(x))));
if isnumeric(v)
    if ~isreal(v) || isempty(v) || numel(v) > 6 * 4096 || ndims(v) > 2
        return
    elseif size(v, 2) == 6 && all(v(:, 4) == 1)
        r = struct('kind', 'sos', 'sos', say(v'));
    elseif isvector(v) && numel(v) <= 4096
        r = struct('kind', 'row', 'row', say(v));
    end
elseif isa(v, 'lti')
    [b, a, ts] = tfdata(v, 'vector');
    if ts == 0 || iscell(b)
        return
    end
    r = struct('kind', 'tf', 'b', say(b), 'a', say(a));
    if ts > 0
        r.fs = say(1 / ts);
    end
elseif isstruct(v) && isscalar(v)
    if isfield(v, 'sos')
        r = struct('kind', 'sos', 'sos', say(v.sos'));
        if isfield(v, 'g')
            r.g = say(v.g);
        end
    elseif isfield(v, 'b') && isfield(v, 'a')
        r = struct('kind', 'tf', 'b', say(v.b), 'a', say(v.a));
    end
    if ~isempty(r) && isfield(v, 'SampleRate') && isnumeric(v.SampleRate) && isscalar(v.SampleRate)
        r.fs = say(v.SampleRate);
    end
end
end

function r = zpk_of(z, p, k)
r = [];
if ~isnumeric(z) || ~isnumeric(p) || ~isnumeric(k) || ~isscalar(k) || ~isreal(k) || isempty(p) || max(numel(z), numel(p)) > 64
    return
end
say = @(x) strtrim(sprintf('%.17g ', reshape([real(x(:)) imag(x(:))].', 1, [])));
r = struct('kind', 'zpk', 'z', say(z), 'p', say(p), 'k', sprintf('%.17g', k));
end

% The .m files of a folder and those in it (not its hidden ones).
function files = m_files(folder, depth)
files = {};
listed = dir(folder);
for k = 1:numel(listed)
    n = listed(k).name;
    if n(1) == '.'
        continue
    end
    if listed(k).isdir && depth < 12
        files = [files m_files(fullfile(folder, n), depth + 1)];
    elseif numel(n) > 2 && strcmp(n(end - 1:end), '.m')
        files{end + 1} = fullfile(folder, n);
    end
end
end

function t = list_json(rows)
parts = cellfun(@(r) jsonencode(r), rows(:)', 'UniformOutput', false);
t = ['[' strjoin(parts, ',') ']'];
end

function r = kid(name, e, v)
r = struct('name', name, 'expr', e, 'class', class(v), 'size', size_text(v), 'value', glance(v), 'kids', (isstruct(v) || iscell(v)) && ~isempty(v));
end

function t = size_text(v)
t = strjoin(arrayfun(@num2str, size(v), 'UniformOutput', false), 'x');
end

function g = glance(v)
g = '';
try
    if ischar(v) && (isrow(v) || isempty(v)) && numel(v) <= 80
        g = ['''' v ''''];
    elseif (isnumeric(v) || islogical(v)) && isscalar(v)
        g = num2str(v, 6);
    elseif (isnumeric(v) || islogical(v)) && isvector(v) && numel(v) <= 10 && ~issparse(v)
        g = mat2str(v, 5);
    elseif isstruct(v) && isscalar(v)
        g = strjoin(fieldnames(v)', ', ');
    end
catch
    g = '';
end
end

function v = plain(v, depth)
if depth > 4
    return
end
if isstruct(v)
    f = fieldnames(v);
    for k = 1:numel(v)
        for j = 1:numel(f)
            v(k).(f{j}) = plain(v(k).(f{j}), depth + 1);
        end
    end
elseif iscell(v)
    for k = 1:numel(v)
        v{k} = plain(v{k}, depth + 1);
    end
elseif isobject(v) || isa(v, 'function_handle')
    v = strtrim(evalc('disp(v)'));
end
end

function figs = figures_now()
figs = sort(findall(0, 'type', 'figure'))';
end

function m = figure_marks()
figs = figures_now();
m = cell(numel(figs), 2);
for k = 1:numel(figs)
    m{k, 1} = figs(k);
    m{k, 2} = figure_sig(figs(k));
end
end

% What a figure shows, in numbers: changed, they say it was drawn on.
function g = figure_sig(f)
objs = findall(f);
g = numel(objs);
for k = 1:numel(objs)
    try
        p = get(objs(k));
        for n = {'xdata', 'ydata', 'zdata', 'cdata', 'xlim', 'ylim'}
            if isfield(p, n{1}) && isnumeric(p.(n{1}))
                d = double(p.(n{1})(:));
                g = [g, numel(d), sum(d(isfinite(d)))];
            end
        end
        if isfield(p, 'string') && ischar(p.string)
            g = [g, sum(double(p.string(:)))];
        end
    catch
    end
end
end

function marks = export_figures(s, id, marks, kind)
figs = figures_now();
now_marks = cell(numel(figs), 2);
for k = 1:numel(figs)
    f = figs(k);
    now_marks{k, 1} = f;
    now_marks{k, 2} = figure_sig(f);
    was = [];
    for j = 1:size(marks, 1)
        if marks{j, 1} == f
            was = marks{j, 2};
        end
    end
    live = getappdata(f, 'blit_drawn');
    if ~isempty(was) && isequal(was, now_marks{k, 2}) && (strcmp(kind, 'L') || isempty(live))
        continue
    end
    setappdata(f, 'blit_drawn', []);
    if strcmp(kind, 'L')
        setappdata(f, 'blit_drawn', 1);
    end
    png = export_one(s, f);
    if ~isempty(png)
        fprintf('\001%s%s %s\n', kind, id, png);
        fflush(stdout);
    end
end
marks = now_marks;
end

function png = export_one(s, f)
folder = getenv('BLIT_PLOTS');
if isempty(folder) || exist(folder, 'dir') ~= 7
    folder = fullfile(s.folder, 'figures');
    if exist(folder, 'dir') ~= 7
        mkdir(folder);
    end
end
name = getappdata(f, 'blit_name');
if isempty(name) || ~strcmp(getappdata(f, 'blit_folder'), folder)
    name = sprintf('%d-%d-%d', round(time() * 1000), getpid(), double(f));
    setappdata(f, 'blit_name', name);
    setappdata(f, 'blit_folder', folder);
    setappdata(f, 'blit_in', 0);
end
ax = blit_picture(f);
if isempty(getappdata(f, 'blit_home'))
    home = zeros(numel(ax), 4);
    for i = 1:numel(ax)
        home(i, :) = [get(ax(i), 'xlim') get(ax(i), 'ylim')];
    end
    setappdata(f, 'blit_home', home);
end
png = blit_picture(f, folder, name);
end

function write_text(file, text)
fid = fopen(file, 'w');
fputs(fid, text);
fclose(fid);
end
)M";

constexpr const char* kFigures = R"M(function blit_figures(mode)
%BLIT_FIGURES The open figures into blit's Plots tab (written by blit).
% blit_figures('live'), from drawnow and pause while a run goes on: each
% figure's picture drawn again in place as the run changes it. ('failed'): those
% once more, as the run left them when it stopped at an error.
persistent next
if nargin < 1
    mode = '';
end
if strcmp(mode, 'start') || ~isempty(getappdata(0, 'blit_busy'))  % (print calls drawnow itself)
    return
end
if strcmp(mode, 'live') && ~isempty(next) && time() < next
    return
end
live = strcmp(mode, 'live');
from = time();
if live && ~isempty(getappdata(0, 'blit_session'))
    blit_session('live');
else
    folder = getenv('BLIT_PLOTS');
    if isempty(folder) || exist(folder, 'dir') ~= 7
        return
    end
    figs = sort(findall(0, 'type', 'figure'))';
    for k = 1:numel(figs)
        f = figs(k);
        name = getappdata(f, 'blit_live');
        if isempty(name)
            if strcmp(mode, 'failed')
                continue
            end
            name = sprintf('%d-%d-%d', round(from * 1000), getpid(), k);
            if live
                setappdata(f, 'blit_live', name);
            end
        end
        blit_picture(f, folder, name);
    end
end
% (Its pictures at most four a second, and at most a quarter of its time.)
next = time() + max(0.25, 3 * (time() - from));
end
)M";

constexpr const char* kPicture = R"M(function out = blit_picture(f, folder, name)
%BLIT_PICTURE A figure as a picture at the Plots tab's size (written by blit).
% blit_picture(F): its axes, the first made first. blit_picture(F, FOLDER,
% NAME): FOLDER/NAME.png, with its title, its axes' boxes and its data beside it.
ax = findall(f, 'type', 'axes');
keep = true(size(ax));
for k = 1:numel(ax)
    keep(k) = ~any(strcmp(get(ax(k), 'tag'), {'legend', 'colorbar'}));
end
ax = flipud(ax(keep)(:));
if nargin == 1
    out = ax;
    return
end
out = '';
w = 800; h = 600; scale = 1;
try
    said = strsplit(strtrim(fileread(fullfile(folder, 'size'))));
    w = str2double(said{1}); h = str2double(said{2}); scale = str2double(said{3});
catch
end
h = min(h, round(w * 3 / 4));
ppi = 96;
set(f, 'paperunits', 'inches', 'paperpositionmode', 'manual', 'papersize', [w h] / scale / ppi, 'paperposition', [0 0 w h] / scale / ppi);
part = fullfile(folder, 'matlab-part');
if exist(part, 'dir') ~= 7
    mkdir(part);
end
tmp = fullfile(part, [name '.png']);
setappdata(0, 'blit_busy', 1);  % (print calls drawnow, blit's: not for this)
free = onCleanup(@() setappdata(0, 'blit_busy', []));
try
    print(f, tmp, '-dpng', sprintf('-r%d', round(ppi * scale)));
catch err
    % (Its own window system not there, or no Ghostscript: gnuplot's, where it is.)
    if ~any(strcmp(available_graphics_toolkits(), 'gnuplot'))
        fprintf(2, 'warning: the figure could not be drawn: %s\n', err.message);
        return
    end
    graphics_toolkit(f, 'gnuplot');
    was = gcf();
    figure(f, 'visible', 'off');
    set(f, 'position', [0 0 w h]);
    drawnow('png', tmp);
    set(0, 'currentfigure', was);
end
lines = '';
for i = 1:numel(ax)
    u = get(ax(i), 'units');
    set(ax(i), 'units', 'normalized');
    p = get(ax(i), 'position');
    set(ax(i), 'units', u);
    xs = get(ax(i), 'xscale');
    ys = get(ax(i), 'yscale');
    v = get(ax(i), 'view');
    if v(2) ~= 90
        xs = 'none';
        ys = 'none';
    end
    lines = [lines sprintf('%d %g %g %g %g %.17g %.17g %.17g %.17g %s %s\n', i - 1, p(1) * w, (1 - p(2) - p(4)) * h, ...
        (p(1) + p(3)) * w, (1 - p(2)) * h, get(ax(i), 'xlim'), get(ax(i), 'ylim'), xs, ys)];
end
write_text(fullfile(folder, [name '.axes']), lines);
data = '';
for i = 1:numel(ax)
    ch = flipud(get(ax(i), 'children')(:));
    for k = 1:numel(ch)
        p = get(ch(k));
        if ~isfield(p, 'xdata') || ~isfield(p, 'ydata') || ~isvector(p.xdata) || numel(p.xdata) ~= numel(p.ydata) || numel(p.xdata) > 200000
            continue
        end
        called = '';
        if isfield(p, 'displayname')
            called = strrep(strrep(p.displayname, "\t", ' '), "\n", ' ');
        end
        if isempty(called)
            called = sprintf('%s %d', p.type, k);
        end
        data = [data sprintf('%d\t%s\t', i - 1, called) sprintf('%.17g,', p.xdata) "\t" sprintf('%.17g,', p.ydata) "\n"];
    end
end
write_text(fullfile(folder, [name '.data']), data);
called = get(f, 'name');
if isempty(called) && ~isempty(ax)
    t = get(get(ax(1), 'title'), 'string');
    if iscell(t)
        t = strjoin(t(:)', ' ');
    end
    called = strtrim(t(:)');
end
if isempty(called)
    called = sprintf('Figure %d', double(f));
end
write_text(fullfile(folder, [name '.title']), called);
out = fullfile(folder, [name '.png']);
rename(tmp, out);
confirm_recursive_rmdir(false, 'local');
if numel(dir(part)) <= 2  % (another run's may be in it)
    [~] = rmdir(part);
end
end

function write_text(file, text)
fid = fopen(file, 'w');
fputs(fid, text);
fclose(fid);
end
)M";

constexpr const char* kPause = R"M(function pause(varargin)
%PAUSE Octave's pause, the figures drawn into blit's Plots tab first (written by blit).
try
    blit_figures('live');
catch
end
if nargin == 0  % (for a key, which nobody can press here: matlab -batch goes on too)
    return
end
builtin('pause', varargin{:});
end
)M";

constexpr const char* kDrawnow = R"M(function drawnow(varargin)
%DRAWNOW Octave's drawnow, and the figures drawn into blit's Plots tab (written by blit).
if nargin > 0 && ~any(strcmp(varargin{1}, {'expose', 'limitrate', 'nocallbacks', 'update'}))
    builtin('drawnow', varargin{:});
    return
end
try
    blit_figures('live');
catch
end
builtin('drawnow');
end
)M";

}  // namespace

const std::vector<OctaveHelper>& octave_helpers() {
    static const std::vector<OctaveHelper> all = {
        {"blit_run.m", kRun},         {"blit_prepare.m", kPrepare}, {"blit_session.m", kSession}, {"blit_figures.m", kFigures},
        {"blit_picture.m", kPicture}, {"live/pause.m", kPause},     {"live/drawnow.m", kDrawnow},
    };
    return all;
}

bool octave_helpers_write(const std::string& dir, std::string* err) {
    if (!fs_mkdirs(dir + "/live", err)) return false;
    for (const OctaveHelper& h : octave_helpers()) {
        const std::string file = dir + "/" + std::string(h.name);
        std::string had;
        if ((!fs_read(file, &had) || had != h.text) && !fs_write(file, h.text, err)) return false;
    }
    return true;
}

std::vector<std::string> octave_session_argv(const std::string& program, const std::string& helpers, const std::string& folder, long owner) {
    return {program, "--no-gui", "--quiet", "--no-history", "--interactive", "-p", helpers, "--eval",
            "blit_session('start', " + matlab_quote(folder) + ", " + std::to_string(owner) + ");", "--persist"};
}

}  // namespace blit
