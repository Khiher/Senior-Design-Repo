function P = yig_calibrate_hall(P, rep, verbose)
%YIG_CALIBRATE_HALL  Simulated bench calibration of the Hall sensor and trim coil.
%
%   P = yig_calibrate_hall(P, rep)   rep from yig_fit_device
%
%   Bench equivalent: at a fixed temperature, write the magnet to about a
%   dozen frequencies across the tuning range; at each, read the true centre
%   frequency on the VNA and the Hall output, then step the trim current
%   and record the frequency change. Fit
%       f^2 [GHz^2] = polyval(hall_p, Hall reading [mT])   (quadratic)
%       trim gain [Hz/A] = polyval(trim_k, f [GHz])         (linear)
%   The centre frequency is not linear in the field (MSSW curve, see
%   plant/yig_f_of_B.m), so a straight-line Hall fit is off by tens of MHz.
%   f^2 = gamma^2*H*(H + Meff) is exactly quadratic in H, and the Hall
%   reading is linear in H, so the quadratic in f^2 removes the bend plus
%   the sensor's coupling, gain error and offset at the calibration
%   temperature (it is also exact for a straight-line f(B)).
%
%   What calibration can NOT remove is temperature drift of the sensor.
%   The firmware divides by (1 + hall_tc_comp*(T - T_cal)) using the
%   datasheet's typical gain tempco; the difference from the true tempco
%   (P.hall.tc_gain) and the offset drift (P.hall.tc_offset) remain.

if nargin < 3, verbose = true; end
n_cal = 12;
f_cal = linspace(rep.f_reset, rep.f_wmax, n_cal);
B_gap = yig_B_of_f(f_cal, P);
B_rd  = yig_hall_ideal(B_gap, P.T0, P)*1e3;          % [mT]
P.ctrl.hall_p = polyfit(B_rd, (f_cal/1e9).^2, 2);
P.ctrl.T_cal  = P.T0;
dI = 0.1;                                             % trim step on the bench [A]
k  = (yig_f_of_B(B_gap + P.trim.kB*dI, P) - f_cal)/dI;
P.ctrl.trim_k = polyfit(f_cal/1e9, k, 1);

if verbose
    fg = linspace(rep.f_reset, rep.f_wmax, 400);
    Bg = yig_hall_ideal(yig_B_of_f(fg, P), P.T0, P)*1e3;
    e3 = max(abs(sqrt(polyval(P.ctrl.hall_p, Bg))*1e9 - fg));
    e1 = max(abs(polyval(polyfit(Bg, fg, 1), Bg) - fg));
    g  = P.hall.tc_gain - P.ctrl.hall_tc_comp;
    s13 = (yig_f_of_B(yig_B_of_f(13e9, P) + 1e-4, P) - 13e9)/1e-4;   % df/dB at 13 GHz [Hz/T]
    fprintf(['Hall calibrated at %g degC on %d points (%.2f-%.2f GHz): fit within %.2f MHz ' ...
             '(a straight line would be off by up to %.0f MHz).\n' ...
             '   Trim gain %.0f MHz/A at %.1f GHz, %.0f MHz/A at %.1f GHz.\n' ...
             '   Uncompensated drift: gain %+.0f ppm/degC (about %+.1f MHz/degC at 13 GHz), offset %.2f G/degC (about %.1f MHz/degC).\n'], ...
        P.T0, n_cal, f_cal(1)/1e9, f_cal(end)/1e9, e3/1e6, e1/1e6, ...
        polyval(P.ctrl.trim_k, f_cal(1)/1e9)/1e6, f_cal(1)/1e9, polyval(P.ctrl.trim_k, f_cal(end)/1e9)/1e6, f_cal(end)/1e9, ...
        g*1e6, g*yig_B_of_f(13e9, P)*s13/1e6, P.hall.tc_offset*1e4, s13*P.hall.tc_offset/P.hall.k/1e6);
end
end
