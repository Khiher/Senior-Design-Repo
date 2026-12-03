function yig_poster_figs(outdir)
%YIG_POSTER_FIGS  Poster-sized figures from the YIG model (PNG, 300 dpi).
%   Run yig_setup first, then:   yig_poster_figs            -> poster_figs/
%                                yig_poster_figs(folder)
%
%   1 pulse_current     coil current of write pulses at the LUT voltages
%   2 write_curve       centre frequency after reset + write vs pulse voltage
%   3 hall_calibration  Hall-estimate error: straight line vs quadratic in f^2
%   4 closed_loop       full test run: target vs true centre frequency
%   5 step_zoom         one 10 -> 12.5 GHz retune, first 3 ms, with pulses

P   = evalin('base', 'YIG');
ref = evalin('base', 'ref_profile');
env = evalin('base', 'env_profile');
if nargin < 1
    outdir = fullfile(fileparts(fileparts(mfilename('fullpath'))), 'poster_figs');
end
if ~exist(outdir, 'dir'), mkdir(outdir); end

C.s1 = hex('#2a78d6');  C.s2 = hex('#eb6834');  C.s3 = hex('#1baf7a');
C.ink = hex('#0b0b0b'); C.ink2 = hex('#52514e'); C.grid = hex('#d9d8d4');
C.band = hex('#e3eefb');

%% 1  pulse current ------------------------------------------------------
Q = P;  Q.sim.Ts = 20e-9;  Q.drv.Vset_err_sd = 0;
Vs = P.lut.V(:)';
f = newfig(C);  hold on
cols = ramp(C.s1, numel(Vs));
for k = 1:numel(Vs)
    [t, I] = pulse_wave(Q, Vs(k));
    plot(t*1e6, I, 'LineWidth', 2.5, 'Color', cols(k,:));
    [Ipk, j] = max(I);
    text(5, interp1(t*1e6, I, 5) + 0.15, sprintf('%g V', Vs(k)), 'FontSize', 16, 'Color', C.ink2, ...
        'VerticalAlignment', 'bottom', 'HorizontalAlignment', 'center');
end
xlabel('time (\mus)'); ylabel('coil current (A)');
title('Write pulse: overdamped RLC discharge');
subtitle(sprintf('L = %.2f \\muH, R = %g \\Omega, C = %g \\muF, peak at %.1f \\mus', ...
    P.drv.L*1e6, P.drv.R, P.drv.C*1e6, t(j)*1e6));
xlim([0 14]); ylim([0 12]);
save_fig(f, outdir, 'pulse_current');

%% 2  write curve (hysteresis -> LUT) -----------------------------------
Ir  = pulse_peak(P, P.lut.V_reset);
ipv = pulse_peak(P, 30)/30;
Vg  = linspace(0, P.ctrl.V_write_max, 120);
fw  = arrayfun(@(v) freq_after(P, Ir, ipv*v), Vg);
f = newfig(C);  hold on
plot(Vg, fw/1e9, 'LineWidth', 2.5, 'Color', C.s1);
plot(P.lut.V, P.lut.f/1e9, 'o', 'MarkerSize', 11, 'LineWidth', 2.5, ...
    'MarkerFaceColor', 'w', 'MarkerEdgeColor', C.s2);
xlabel('write pulse voltage (V)'); ylabel('centre frequency (GHz)');
title('Frequency set by one write pulse after a reset');
subtitle('Preisach AlNiCo model fitted to the vendor LUT');
legend({'model', 'vendor LUT (PCB1)'}, 'Location', 'northwest', 'Box', 'off');
save_fig(f, outdir, 'write_curve');

%% 3  frequency vs field + Hall calibration ------------------------------
fr = linspace(min(fw), max(fw), 400);
B  = yig_B_of_f(fr, P);
f = newfig(C);  ax = gca;
hr = yig_hall_ideal(B, P.T0, P)*1e3;
e_lin = (polyval(polyfit(hr, fr, 1), hr) - fr)/1e6;
e_q   = (sqrt(polyval(P.ctrl.hall_p, hr))*1e9 - fr)/1e6;
hold(ax, 'on')
plot(ax, fr/1e9, e_lin, 'LineWidth', 2.5, 'Color', C.s2);
plot(ax, fr/1e9, e_q,   'LineWidth', 2.5, 'Color', C.s1);
yline(ax, [-10 10], ':', 'Color', C.ink2, 'LineWidth', 1.5);
xlabel(ax, 'centre frequency (GHz)'); ylabel(ax, 'Hall estimate error (MHz)');
title(ax, 'Hall sensor calibration error');
subtitle(ax, 'f is not linear in B (MSSW curve), but f^2 is quadratic in the Hall reading');
legend(ax, {sprintf('straight line (max %.0f MHz)', max(abs(e_lin))), ...
            'quadratic fit of f^2 (< 0.01 MHz)', '\pm10 MHz spec'}, ...
       'Location', 'southeast', 'Box', 'off');
ylim(ax, [-100 175]);
save_fig(f, outdir, 'hall_calibration');

%% 4  closed-loop run ----------------------------------------------------
fprintf('Running closed-loop sim (%.2f s)...\n', P.sim.Tstop);
Pd = P;  Pd.sim.log_decim = 1;   % log every 1 us so the pulses show
s = yig_sim_chunk(Pd, ref, env, round(P.sim.Tstop/P.sim.Ts));
t = s.t*1e3;
f = newfig(C, [100 100 1500 650]);  hold on
stairs(t, s.ref/1e9, '--', 'LineWidth', 2, 'Color', C.ink2);
plot(t, s.truth(:,9)/1e9, 'LineWidth', 2.5, 'Color', C.s1);
xline(200, ':', 'Color', C.ink2, 'LineWidth', 1.5);
text(202, 13.2, '0.5 mT stray-field step', 'FontSize', 14, 'Color', C.ink2, 'VerticalAlignment', 'top');
xlabel('time (ms)'); ylabel('centre frequency (GHz)');
title('Closed-loop tuning across the band');
subtitle('target steps 10 \rightarrow 12.5 \rightarrow 5 \rightarrow 5.02 \rightarrow 7.5 GHz, 25\rightarrow37 \circC drift');
legend({'target', 'true centre frequency'}, 'Location', 'northeast', 'Box', 'off');
ylim([4 13.5]);
save_fig(f, outdir, 'closed_loop');
R = yig_spec_report(s, P, ref, false);

%% 5  zoom on one step ---------------------------------------------------
t0 = 80;  w = t >= t0 - 0.1 & t <= t0 + 3;
tz = t(w) - t0;  err = (s.truth(w,9) - s.ref(w))/1e6;
f = newfig(C, [100 100 1500 800]);
tl = tiledlayout(f, 2, 1, 'TileSpacing', 'compact', 'Padding', 'compact');
ax1 = nexttile(tl); style(ax1, C); hold(ax1, 'on')
patch(ax1, [tz(1) tz(end) tz(end) tz(1)], [-10 -10 10 10], C.band, 'EdgeColor', 'none');
plot(ax1, tz, err, 'LineWidth', 2.5, 'Color', C.s1);
ylim(ax1, [-150 150]); ylabel(ax1, 'f_0 - target (MHz)');
title(ax1, sprintf('Retune 10 \\rightarrow 12.5 GHz: within \\pm10 MHz in %.2f ms', R.t_resp(2)*1e3));
xline(ax1, R.t_resp(2)*1e3, ':', 'Color', C.ink2, 'LineWidth', 1.5);
text(ax1, tz(end), 10, '\pm10 MHz spec ', 'FontSize', 14, 'Color', C.ink2, ...
    'HorizontalAlignment', 'right', 'VerticalAlignment', 'bottom');
ax2 = nexttile(tl); style(ax2, C); hold(ax2, 'on')
plot(ax2, tz, s.truth(w,1), 'LineWidth', 2, 'Color', C.s2);
ylabel(ax2, 'coil current (A)'); xlabel(ax2, 'time after command (ms)');
title(ax2, 'Coil pulses (reset down, write up), each ~10 \mus');
linkaxes([ax1 ax2], 'x');  xlim(ax1, [tz(1) tz(end)]);
save_fig(f, outdir, 'step_zoom');

fprintf('Response times (ms): %s\n', mat2str(round(R.t_resp'*1e3, 2)));
fprintf('Figures in %s\n', outdir);
end

%% ======================================================================
function f = newfig(C, pos)
if nargin < 2, pos = [100 100 1000 650]; end
f = figure('Color', 'w', 'Position', pos, 'Visible', 'off');
try, theme(f, 'light'); catch, end
style(gca, C);
end

function style(ax, C)
set(ax, 'Color', 'w', 'FontSize', 16, 'LineWidth', 1, 'XColor', C.ink2, 'YColor', C.ink2, ...
    'GridColor', C.grid, 'GridAlpha', 1, 'Box', 'off', 'TickDir', 'out');
grid(ax, 'on');
ax.Title.FontSize = 20;  ax.Title.Color = C.ink;  ax.Title.FontWeight = 'bold';
ax.Subtitle.FontSize = 15; ax.Subtitle.Color = C.ink2;
end

function save_fig(f, d, name)
exportgraphics(f, fullfile(d, [name '.png']), 'Resolution', 300);
exportgraphics(f, fullfile(d, [name '.pdf']), 'ContentType', 'vector');
close(f);
end

function c = hex(h), c = sscanf(h(2:end), '%2x')'/255; end

function M = ramp(c, n)
a = linspace(0.35, 1, n)';
M = (1 - a).*[1 1 1] + a.*c;
end

function [t, I] = pulse_wave(P, V)
P.drv.Vc0 = V;
clear yig_driver_step
u = [V; 0; 1; 0; 0; 0];
yig_driver_step(u, P);
u(2) = 1;  N = round(20e-6/P.sim.Ts);
I = zeros(N+1, 1);
for k = 1:N
    d = yig_driver_step(u, P);
    I(k+1) = d(1);
end
t = (0:N)'*P.sim.Ts;
clear yig_driver_step
end

function Ipk = pulse_peak(P, V)
P.drv.Vset_err_sd = 0;  P.drv.Vc0 = V;
clear yig_driver_step
u = [V; 0; 1; 0; 0; 0];
yig_driver_step(u, P);
u(2) = 1;  Ipk = 0;
for k = 1:2000
    d = yig_driver_step(u, P);
    Ipk = max(Ipk, abs(d(1)));
    if k > 2 && d(3) < 0.5, break; end
end
clear yig_driver_step
end

function f = freq_after(P, Ir, Iw)
yig_magnet_step(0, P, true);
yig_magnet_step(-Ir, P);
mag = yig_magnet_step(0, P);
if Iw > 0
    yig_magnet_step(Iw, P);
    mag = yig_magnet_step(0, P);
end
f = yig_f_of_B(P.gap.B_pass + P.gap.Bmax*mag(1), P);
end
