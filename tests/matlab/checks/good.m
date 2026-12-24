% The same work as bad.m, as it should be: blit's checks say nothing of it.
function good(n, files)
    squares = zeros(1, n);
    for i = 1:n
        squares(i) = i^2;
    end
    names = cell(1, n);
    for i = 1:n
        names{i} = files(i).name;
    end
    total = zeros(n, 1);
    for i = n:-1:1
        total(i) = rand;
    end
    lines = cell(1, n);
    for i = 1:n
        lines{i} = sprintf('%d\n', i);
    end
    report = [lines{:}];
    kept = squares(squares > 3);
    accepted = [];
    for i = 1:n
        accepted(end+1) = i;                    %#ok<AGROW> (a few at most)
    end
    disp(squares), disp(names), disp(total), disp(report), disp(kept), disp(accepted)
end

function y = copies(A, x, n)
    big = x(x > 3);
    first = sum(A(:, 1));
    y = zeros(1, n);
    for i = 1:n
        y(i) = first * i;
        column = A(:, i);
        y(i) = y(i) + sum(column);
    end
    work = big * 2;
    work(1) = 0;
    y = y + sum(work);
end

function s = smooth(s)
    for pass = 1:20
        s = halve(s);
    end
end
function s = halve(s)
    s(1) = s(1) / 2;
end

function expands(n, A)
    t = (0:n-1).';
    y = zeros(n, 1);
    e = y - t;
    x = zeros(3, 1);
    for i = 1:3, x(i) = i; end
    d = max(x, A(:, 2));
    s = zeros(1, n);
    for i = 1:n
        s = s + A(i, :);
    end
    centred = A - mean(A);
    pairs = y(:) - t(:).';
    disp(e), disp(d), disp(s), disp(centred), disp(pairs)
end

function best = parallel(n, v)
    best = 0;
    y = zeros(1, n);
    total = 0;
    all = [];
    parfor i = 1:n
        w = v(i) * 2;
        y(i) = w + v(n + 1 - i);
        total = total + w;
        best = max(best, w);
        all = [all, w];
        for j = 1:3
            if w > j, break, end
        end
    end
    h = accumarray(v(:), 1);
    disp(y), disp(total), disp(all), disp(h)
end

function y = gpu(x)
    g = gpuArray(x);
    y = gather(g * 2);
    n = 20;
    for i = 1:n
        g = g + 1;
    end
    z = arrayfun(@each, g);
    y = y + gather(z);
end
function r = each(v)
    r = v + 1;
    while r < 10
        r = r * 2;
    end
end
