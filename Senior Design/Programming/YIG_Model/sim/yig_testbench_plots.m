function yig_testbench_plots(outdir)
%YIG_TESTBENCH_PLOTS  Plots from the CSV files written by yig_testbench.
%   yig_testbench_plots            reads and writes ../testbench
%   yig_testbench_plots(outdir)
%
%   plots/response_times.png   every retune's response time, per board and strategy
%   plots/response_vs_step.png response time vs size of the frequency move
%   plots/spec_pass.png        share of retunes meeting the 1 ms and +/-10 MHz specs
%   plots/random_hops.png      target vs true frequency, random hops, each board
%   plots/env_stress.png       tuning error under temperature drift and stray field

root = fileparts(fileparts(mfilename('fullpath')));
if nargin < 1, outdir = fullfile(root, 'testbench'); end
pd = fullfile(outdir, 'plots');  if ~exist(pd, 'dir'), mkdir(pd); end
S = readtable(fullfile(outdir, 'steps.csv'), 'TextType', 'string');
rng(0);                                            % same jitter every time

C.b = {hex('#2a78d6'), hex('#eb6834'), hex('#1baf7a')};       % board colours
C.ink = hex('#0b0b0b'); C.ink2 = hex('#52514e'); C.grid = hex('#d9d8d4');
C.band = hex('#e3eefb'); C.shade = hex('#f2f1ee');
boards = unique(S.board, 'stable');
names  = arrayfun(@short_name, boards);
mk = {'o', '^'};

%% 1  response time per board and strategy ------------------------------
W = ~isnan(S.f_from_GHz);                          % leave out cold starts
f = newfig(C, [100 100 1400 650]);  hold on
x = 0;  xt = [];  xl = {};
for b = 1:numel(boards)
    for st = 1:2
        x = x + 1;
        r = S.t_resp_ms(W & S.board == boards(b) & S.strategy == st);
        j = x + 0.28*(rand(numel(r), 1) - 0.5);
        scatter(j, r, 60, C.b{b}, mk{st}, 'filled', 'MarkerFaceAlpha', 0.75, ...
            'MarkerEdgeColor', 'w', 'LineWidth', 0.5);
        plot(x + [-0.25 0.25], median(r)*[1 1], '-', 'Color', C.ink, 'LineWidth', 2.5);
        xt(end+1) = x;  xl{end+1} = sprintf('%s\\newlinestrategy %d', names(b), st); %#ok<AGROW>
    end
    x = x + 0.6;
end
yline(1, '--', 'Color', C.ink2, 'LineWidth', 1.5);
text(x - 0.5, 1, '1 ms spec', 'Color', C.ink2, 'FontSize', 14, ...
    'VerticalAlignment', 'bottom', 'HorizontalAlignment', 'right');
set(gca, 'XTick', xt, 'XTickLabel', xl, 'TickLabelInterpreter', 'tex', 'XTickLabelRotation', 0);
xlim([0.3 x - 0.3]);  ylabel('response time (ms)');
title('Response time of every retune');
subtitle(sprintf('%d retunes per board and strategy; bar = median; cold starts left out', ...
    nnz(W & S.board == boards(1) & S.strategy == 1)));
save_fig(f, pd, 'response_times');

%% 2  response time vs size of the move (strategy 2) ---------------------
f = newfig(C);  hold on
h = gobjects(numel(boards), 1);
for b = 1:numel(boards)
    w = W & S.board == boards(b) & S.strategy == 2 & S.t_resp_ms > 0;
    h(b) = scatter(abs(S.df_MHz(w)), S.t_resp_ms(w), 70, C.b{b}, 'filled', ...
        'MarkerFaceAlpha', 0.8, 'MarkerEdgeColor', 'w');
end
yline(1, '--', 'Color', C.ink2, 'LineWidth', 1.5);
set(gca, 'XScale', 'log');  xlim([3 1.2e4]);
xlabel('size of the frequency move (MHz)');  ylabel('response time (ms)');
title('Response time vs size of the move (strategy 2)');
subtitle('moves under ~15 MHz are handled by the trim coil alone; larger ones need coil pulses');
legend(h, cellstr(names), 'Location', 'northwest', 'Box', 'off');
save_fig(f, pd, 'response_vs_step');

%% 3  spec pass rates -----------------------------------------------------
f = newfig(C, [100 100 1300 600]);
tl = tiledlayout(f, 1, 2, 'TileSpacing', 'compact', 'Padding', 'compact');
metrics = {'meets_1ms', 'response < 1 ms'; 'meets_10MHz', 'stays within \pm10 MHz afterwards'};
sc = {hex('#2a78d6'), hex('#eb6834')};
for m = 1:2
    ax = nexttile(tl);  style(ax, C);  hold(ax, 'on')
    v = zeros(numel(boards), 2);
    for b = 1:numel(boards)
        for st = 1:2
            w = W & S.board == boards(b) & S.strategy == st;
            v(b, st) = 100*mean(S.(metrics{m,1})(w));
        end
    end
    hb = bar(ax, v, 0.75, 'EdgeColor', 'w', 'LineWidth', 1.5);
    for st = 1:2
        hb(st).FaceColor = sc{st};
        text(ax, hb(st).XEndPoints, v(:,st) + 2, compose('%.0f%%', v(:,st)), ...
            'HorizontalAlignment', 'center', 'VerticalAlignment', 'bottom', ...
            'FontSize', 13, 'Color', C.ink2);
    end
    set(ax, 'XTick', 1:numel(boards), 'XTickLabel', cellstr(names), 'XTickLabelRotation', 0);
    ylim(ax, [0 110]);  ylabel(ax, '% of retunes');  title(ax, metrics{m,2});
    if m == 1, legend(ax, hb, {'strategy 1', 'strategy 2'}, 'Location', 'northwest', 'Box', 'off'); end
end
title(tl, 'Share of retunes meeting each spec', 'FontSize', 20, 'FontWeight', 'bold', 'Color', C.ink);
save_fig(f, pd, 'spec_pass');

%% 4  random hops time series --------------------------------------------
f = newfig(C, [100 100 1500 900]);
tl = tiledlayout(f, numel(boards), 1, 'TileSpacing', 'compact', 'Padding', 'compact');
for b = 1:numel(boards)
    R = readtable(fullfile(outdir, 'runs', sprintf('%s_s2_random_hops.csv', boards(b))));
    ax = nexttile(tl);  style(ax, C);  hold(ax, 'on')
    stairs(ax, R.t_ms, R.f_target_GHz, '--', 'Color', C.ink2, 'LineWidth', 1.8);
    plot(ax, R.t_ms, R.f_true_GHz, 'Color', C.b{b}, 'LineWidth', 2);
    ylim(ax, [3 14.5]);  ylabel(ax, 'GHz');
    title(ax, names(b), 'FontSize', 16);
    if b == 1, legend(ax, {'target', 'true centre frequency'}, 'Location', 'northeast', ...
            'Box', 'off', 'Orientation', 'horizontal'); end
    if b < numel(boards), ax.XTickLabel = []; end
end
xlabel(ax, 'time (ms)');
title(tl, 'Random frequency hops (strategy 2), 25 ms per target', 'FontSize', 20, ...
    'FontWeight', 'bold', 'Color', C.ink);
save_fig(f, pd, 'random_hops');

%% 5  environment stress --------------------------------------------------
f = newfig(C, [100 100 1500 850]);
tl = tiledlayout(f, 2, 1, 'TileSpacing', 'compact', 'Padding', 'compact');
ax1 = nexttile(tl, [1 1]);  style(ax1, C);  hold(ax1, 'on')
R0 = readtable(fullfile(outdir, 'runs', sprintf('%s_s2_env_stress.csv', boards(1))));
on = shade_spans(ax1, R0.t_ms, R0.stray_mT ~= 0, [-60 60], C.shade);
patch(ax1, [0 R0.t_ms(end) R0.t_ms(end) 0], [-10 -10 10 10], C.band, 'EdgeColor', 'none');
h = gobjects(numel(boards), 1);
for b = 1:numel(boards)
    R = readtable(fullfile(outdir, 'runs', sprintf('%s_s2_env_stress.csv', boards(b))));
    h(b) = plot(ax1, R.t_ms, R.err_MHz, 'Color', C.b{b}, 'LineWidth', 1.8);
end
ylim(ax1, [-60 60]);  ylabel(ax1, 'f_0 - target (MHz)');
xline(ax1, [120 240], ':', 'Color', C.ink2, 'LineWidth', 1.2);
legend(ax1, [h; on], [cellstr(names); {'stray field \pm0.5 mT on'}], 'Location', 'northoutside', ...
    'Box', 'off', 'Orientation', 'horizontal');
title(ax1, 'Tuning error: hold 5, 9, 12.5 GHz (strategy 2); spikes past \pm60 MHz are clipped');
ax1.XTickLabel = [];
ax2 = nexttile(tl);  style(ax2, C);  hold(ax2, 'on')
shade_spans(ax2, R0.t_ms, R0.stray_mT ~= 0, [20 50], C.shade);
plot(ax2, R0.t_ms, R0.temp_C, 'Color', C.ink, 'LineWidth', 2);
ylim(ax2, [20 50]);  ylabel(ax2, 'temperature (\circC)');  xlabel(ax2, 'time (ms)');
title(ax2, 'Temperature ramp');
linkaxes([ax1 ax2], 'x');  xlim(ax1, [0 R0.t_ms(end)]);
save_fig(f, pd, 'env_stress');
fprintf('Plots in %s\n', pd);
end

%% ======================================================================
function n = short_name(b)
% pcb1_yig12_20260223 -> PCB1-YIG12,  pcb2_old_20250611 -> PCB2-old
p = split(regexprep(char(b), '_\d{8}$', ''), '_');
n = string(upper(p{1})) + "-" + string(p{2});
if p{2} ~= "old", n = upper(n); end
end

function h = shade_spans(ax, t, on, yl, col)
d = diff([0; on(:); 0]);  a = find(d == 1);  e = find(d == -1) - 1;
h = gobjects(1);
for i = 1:numel(a)
    h = patch(ax, t([a(i) e(i) e(i) a(i)]), yl([1 1 2 2]), col, 'EdgeColor', 'none');
end
end

function f = newfig(C, pos)
if nargin < 2, pos = [100 100 1000 650]; end
f = figure('Color', 'w', 'Position', pos, 'Visible', 'off');
try, theme(f, 'light'); catch, end
style(gca, C);
end

function style(ax, C)
set(ax, 'Color', 'w', 'FontSize', 15, 'LineWidth', 1, 'XColor', C.ink2, 'YColor', C.ink2, ...
    'GridColor', C.grid, 'GridAlpha', 1, 'Box', 'off', 'TickDir', 'out');
grid(ax, 'on');
ax.Title.FontSize = 18;  ax.Title.Color = C.ink;  ax.Title.FontWeight = 'bold';
ax.Subtitle.FontSize = 14; ax.Subtitle.Color = C.ink2;
end

function save_fig(f, d, name)
exportgraphics(f, fullfile(d, [name '.png']), 'Resolution', 200);
close(f);
end

function c = hex(h), c = sscanf(h(2:end), '%2x')'/255; end
