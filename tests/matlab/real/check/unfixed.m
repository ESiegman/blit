function y = unfixed(x)
a = x
b = 'é日本', c = 3
if x == 1 | x == 2 & x > 0
    y = 1
end
if length(find(x)) > 0, y = 1; end
y = isstr(x);
z = strfind(x, 'a');
if strcmp(lower(x), 'q') disp('q'), end
for i=[1:10], y(i) = i; end
k = [1 2 3]';
if (x == true) y = 2; end
n = size(x); q = n(1);
s = sprintf('%d', 3); disp(sprintf('%d', 4));
t = regexp(x, 'a', 'once');
[u, v] = max(x);
w = find(x > 1); y(find(x > 2)) = 0;
if isempty(strfind(x, 'b')), y = 3; end
error(sprintf('bad %d', x));
try, foo; catch ME, end
fclose all
r = eval('x')   % why
m = inv(x)*b;
h = numel(x(:));
str = ['abc' ; 'def'], end
