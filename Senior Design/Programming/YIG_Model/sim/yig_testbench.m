function T = yig_testbench(outdir, boards, strategies)
%YIG_TESTBENCH  Run every board and controller strategy through a set of
%   retuning scenarios with the script sim, and save the results as CSV.
%
%     yig_testbench                         all boards, strategies 1 and 2
%     yig_testbench(outdir, boards, strategies)
%
%   Needs only the model folders on the path (run yig_setup once, or this
%   function adds them). Each board is fitted to its own LUT first.
%
%   Scenarios (all targets inside 4.6-12.8 GHz, every board's LUT range):
%     sweep_up      4.6 -> 12.5 GHz in ~1 GHz steps, 25 ms each
%     sweep_down    the same, downwards
%     random_hops   16 random targets (fixed seed), 25 ms each
%     small_steps   8 GHz +/- 5..200 MHz moves, 25 ms each
%     env_stress    hold 5, 9 and 12.5 GHz for 120 ms each while the
%                   temperature ramps 25 -> 45 degC and a +/-0.5 mT stray
%                   field steps on and off
%   Every scenario starts from a demagnetised magnet (cold start), so its
%   first step is reported with f_from = NaN.
%
%   Output (outdir, default ../testbench):
%     steps.csv     one row per target change: response time, worst error
%                   afterwards, time out of spec, pulses used, standby power
%     summary.csv   one row per board x strategy (cold starts left out)
%     pulses.csv    every coil pulse: time, kind (reset/write/reverse/restore),
%                   charge voltage, peak current
%     runs/*.csv    time series per board x strategy x scenario, 100 us steps
%   The plots are made by yig_testbench_plots(outdir).

root = fileparts(fileparts(mfilename('fullpath')));
addpath(root, fullfile(root,'params'), fullfile(root,'plant'), ...
        fullfile(root,'control'), fullfile(root,'sim'), fullfile(root,'devices'));
if nargin < 1 || isempty(outdir), outdir = fullfile(root, 'testbench'); end
if nargin < 2 || isempty(boards)
    boards = {'pcb1_yig12_20260223', 'pcb2_old_20250611', 'pcb2_yig6_20260223'};
end
if nargin < 3 || isempty(strategies), strategies = [1 2]; end
rundir = fullfile(outdir, 'runs');
if ~exist(rundir, 'dir'), mkdir(rundir); end

SC = scenarios();
steps = {};  pulses = {};  summ = {};
for b = 1:numel(boards)
    dev = feval(boards{b});
    fprintf('\n=== %s: fitting magnet to LUT ...\n', dev.name);
    [P0, FIT] = yig_fit_device(yig_params(dev));
    P0 = yig_calibrate_hall(P0, FIT);
    P0.sim.log_decim = 2;                       % 2 us: keeps the ~10 us pulses
    for st = strategies
        P = P0;  P.ctrl.strategy = st;
        rb = {};
        for k = 1:numel(SC)
            sc = SC(k);
            rng(1000*b + 10*st + k);                % reproducible noise
            tic;
            s = yig_sim_chunk(P, sc.ref, sc.env, round(sc.Tstop/P.sim.Ts));
            wall = toc;
            R = yig_spec_report(s, P, sc.ref, false);
            ev = pulse_events(s, P);
            fprintf('  strategy %d  %-12s %5.0f ms sim in %5.1f s   resp (ms): %s\n', st, sc.name, ...
                sc.Tstop*1e3, wall, mat2str(round(R.t_resp'*1e3, 2)));
            tag = sprintf('%s_s%d_%s', boards{b}, st, sc.name);
            save_run(fullfile(rundir, [tag '.csv']), s, sc.env);
            rows = step_rows(boards{b}, dev.name, st, sc, R, ev, P);
            steps = [steps; rows]; %#ok<AGROW>
            rb = [rb; rows]; %#ok<AGROW>
            for e = 1:numel(ev.t)
                pulses(end+1, :) = {boards{b}, st, sc.name, ev.t(e)*1e3, ev.kind{e}, ...
                    ev.V0(e), ev.Ipk(e)}; %#ok<AGROW>
            end
        end
        summ(end+1, :) = summary_row(boards{b}, dev.name, st, rb); %#ok<AGROW>
    end
end

T = cell2table(steps, 'VariableNames', {'board', 'board_name', 'strategy', 'scenario', ...
    'step', 't_cmd_ms', 'f_from_GHz', 'f_to_GHz', 'df_MHz', 't_resp_ms', 'meets_1ms', ...
    'max_err_after_MHz', 'meets_10MHz', 't_out_of_spec_ms', 'n_pulses', 'n_reset', ...
    'n_write', 'n_reverse', 'pulse_energy_mJ', 'standby_power_mW', 'standby_frac'});
writetable(T, fullfile(outdir, 'steps.csv'));
writetable(cell2table(pulses, 'VariableNames', {'board', 'strategy', 'scenario', ...
    't_ms', 'kind', 'V_charge', 'I_peak_A'}), fullfile(outdir, 'pulses.csv'));
writetable(cell2table(summ, 'VariableNames', {'board', 'board_name', 'strategy', ...
    'n_steps', 'resp_median_ms', 'resp_p90_ms', 'resp_max_ms', 'pct_meets_1ms', ...
    'pct_meets_10MHz', 'pulses_per_step', 'standby_power_mW'}), fullfile(outdir, 'summary.csv'));
fprintf('\nWrote %d steps to %s\n', height(T), outdir);
end

%% ======================================================================
function SC = scenarios()
hold = 25e-3;
env0 = [0 25 0; 10 25 0];                       % 25 degC, no stray field
mk = @(name, f, env) struct('name', name, ...
    'ref', [(0:numel(f)-1)'*hold, f(:)*1e9], 'env', env, 'Tstop', numel(f)*hold);
up = [4.6 5.5 6.5 7.5 8.5 9.5 10.5 11.5 12.5];
r = RandStream('mt19937ar', 'Seed', 42);
hops = round((4.6 + (12.8 - 4.6)*rand(r, 1, 16))*100)/100;
small = 8 + [0 5 0 10 0 20 0 50 0 100 0 200]/1e3;
SC(1) = mk('sweep_up', up, env0);
SC(2) = mk('sweep_down', fliplr(up), env0);
SC(3) = mk('random_hops', hops, env0);
SC(4) = mk('small_steps', small, env0);
% environment stress: three holds of 120 ms, temperature ramp, field steps
h = 0.12;
SC(5).name = 'env_stress';
SC(5).ref = [0 5e9; h 9e9; 2*h 12.5e9];
SC(5).env = [0      25 0
             0.03   27.5 0
             0.03   27.5 0.5e-3
             0.06   30 0.5e-3
             0.06   30 0
             h+0.03 32.5 0
             h+0.03 32.5 -0.5e-3
             h+0.06 35 -0.5e-3
             h+0.06 35 0
             2*h+0.03 40 0
             2*h+0.03 40 0.5e-3
             2*h+0.06 42.5 0.5e-3
             2*h+0.06 42.5 0
             3*h    45 0];
SC(5).Tstop = 3*h;
end

function ev = pulse_events(s, P)
% one entry per coil pulse: rising edge of the driver's busy flag
busy = s.truth(:,3) > 0.5;
e = find(diff([0; busy]) == 1);
ev.t = s.t(e);  n = numel(e);
ev.V0 = zeros(n,1);  ev.Ipk = zeros(n,1);  ev.kind = cell(n,1);
for i = 1:n
    j = e(i):min(e(i) + 20, numel(busy));
    [~, m] = max(abs(s.truth(j,1)));  ev.Ipk(i) = s.truth(j(m),1);
    jb = max(e(i) - 1, 1);
    ev.V0(i) = s.u(jb,1);
    if ev.Ipk(i) > 0
        ev.kind{i} = 'write';
    elseif abs(ev.V0(i) - P.ctrl.V_reset) < 0.5
        ev.kind{i} = 'reset';
    else
        ev.kind{i} = 'reverse';
    end
end
end

function rows = step_rows(board, name, st, sc, R, ev, P)
n = size(sc.ref, 1);  t_cmd = [sc.ref(:,1); sc.Tstop];
rows = cell(n, 21);
for k = 1:n
    w = ev.t >= t_cmd(k) & ev.t < t_cmd(k+1);
    kinds = ev.kind(w);
    if k == 1, f_from = NaN; else, f_from = sc.ref(k-1,2); end
    E = sum(0.5*P.drv.C*ev.V0(w).^2)*1e3;
    rows(k,:) = {board, name, st, sc.name, k, t_cmd(k)*1e3, f_from/1e9, sc.ref(k,2)/1e9, ...
        (sc.ref(k,2) - f_from)/1e6, R.t_resp(k)*1e3, R.t_resp(k) < 1e-3, ...
        R.max_err(k)/1e6, R.max_err(k) <= P.ctrl.spec_tol, R.t_out(k)*1e3, nnz(w), ...
        sum(strcmp(kinds, 'reset')), sum(strcmp(kinds, 'write')), ...
        sum(strcmp(kinds, 'reverse')), E, R.P_standby(k)*1e3, R.standby_frac(k)};
end
end

function row = summary_row(board, name, st, rb)
rb = rb(~isnan(cell2mat(rb(:,7))), :);          % leave out cold starts (f_from = NaN)
t  = cell2mat(rb(:,10));  ok1 = cell2mat(rb(:,11));  ok10 = cell2mat(rb(:,13));
np = cell2mat(rb(:,15));  ps = cell2mat(rb(:,20));
row = {board, name, st, numel(t), median(t, 'omitnan'), prctile(t, 90), max(t), ...
    100*mean(ok1), 100*mean(ok10), mean(np), mean(ps, 'omitnan')};
end

function save_run(f, s, env)
% 100 us time series; coil current is the peak in each bin so pulses show
D = round(100e-6/median(diff(s.t)));
n = floor(numel(s.t)/D);  i = (0:n-1)*D + 1;
Ic = reshape(s.truth(1:n*D,1), D, n);
[~, m] = max(abs(Ic), [], 1);
Ipk = Ic(sub2ind(size(Ic), m, 1:n))';
t = s.t(i);
E = zeros(numel(t), 2);
for q = 1:numel(t), E(q,:) = env_at(env, t(q))'; end
Tc = E(:,1);  Bd = E(:,2);
tbl = table(round(t*1e3, 3), s.ref(i)/1e9, round(s.truth(i,9)/1e9, 6), ...
    round((s.truth(i,9) - s.ref(i))/1e6, 3), round(Ipk, 3), round(s.truth(i,5), 4), ...
    s.u(i,8), round(Tc, 2), Bd*1e3, ...
    'VariableNames', {'t_ms', 'f_target_GHz', 'f_true_GHz', 'err_MHz', 'coil_peak_A', ...
    'trim_A', 'mode', 'temp_C', 'stray_mT'});
writetable(tbl, f);
end

function e = env_at(env, t)
% same interpolation as yig_sim_chunk: linear, later row wins on duplicate times
k = find(env(:,1) <= t, 1, 'last');
if isempty(k), e = env(1, 2:3)'; return; end
if k == size(env, 1), e = env(k, 2:3)'; return; end
a = (t - env(k,1)) / (env(k+1,1) - env(k,1));
e = ((1-a)*env(k, 2:3) + a*env(k+1, 2:3))';
end
