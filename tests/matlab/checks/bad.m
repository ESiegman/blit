% What blit's own checks of MATLAB code report: each line marked %! with the ID.
function bad(n, files)
    for i = 1:n
        squares(i) = i^2;                       %! AGROW
    end
    names = {};
    for i = 1:n
        names{end+1} = files(i).name;           %! AGROW
    end
    total = [];
    while numel(total) < n
        total = [total; rand];                  %! AGROW
    end
    report = '';
    for i = 1:n
        report = [report sprintf('%d\n', i)];   %! AGROW
    end
    k = 0;
    for i = 1:n
        if squares(i) > 3
            k = k + 1;
            kept(k).value = i;                  %! AGROW
        end
    end
    disp(squares), disp(names), disp(total), disp(report), disp(kept)
end

function y = copies(A, x, n)
    big = x(find(x > 3));                       %! FNDSB
    y = zeros(1, n);
    for i = 1:n
        y(i) = sum(A(:, 1)) * i;                %! copy
    end
    raw = big * 2;
    work = raw;                                 %! copy
    work(1) = 0;
    y = y + sum(work);
end

function s = smooth(s0)
    for pass = 1:20
        s0 = halve(s0);
    end
    s = s0;
end
function out = halve(in)
    out = in;                                   %! copy
    out(1) = out(1) / 2;
end

function expands(n, A)
    t = 0:n-1;
    y = zeros(n, 1);
    e = y - t;                                  %! expand
    x = [];
    for i = 1:3, x(i) = i; end
    d = max(x, A(:, 2));                        %! expand
    s = zeros(n, 1);
    for i = 1:n
        s = s + A(i, :);                        %! expand
    end
    disp(e), disp(d), disp(s)
end

function best = parallel(n, v)
    best = 0;
    prev = 0;
    y = zeros(1, n);
    h = zeros(1, 10);
    parfor i = 1:2:n                            %! parfor
        y(i) = v(i);
    end
    parfor i = 2:n
        y(i) = y(i-1) + v(i);                   %! parfor
    end
    parfor i = 1:n
        h(v(i)) = h(v(i)) + 1;                  %! parfor
    end
    parfor i = 1:n
        y(i) = v(i) - prev;                     %! parfor
        prev = v(i);
    end
    parfor i = 1:n
        if v(i) > 3, break, end                 %! parfor
        eval('z = 1;');                         %! parfor
    end
    parfor i = 1:n
        last = v(i);                            %! parfor
    end
    disp(last), disp(y), disp(h)
end

function y = gpu(x)
    g = gpuArray(x);
    n = numel(x);
    y = zeros(1, n);
    for i = 1:n
        y(i) = g(i) * 2;                        %! gpu
    end
    for i = 1:n
        k = gpuArray(x);                        %! gpu
        y(i) = y(i) + gather(sum(k));
    end
    z = arrayfun(@each, g);
    y = y + gather(z);
end
function r = each(v)
    r = sum([v, 1]);                            %! gpu
end
