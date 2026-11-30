function f = yig_f_of_B(B, P)
%YIG_F_OF_B  Filter centre frequency for a gap field B [T].  Codegen-compatible.
%
%   P.yig.curve = 1  vendor's straight line:  f = gamma*|B| + f_anis
%                    (fc [MHz] = 2.8*B [G] + 2217)
%   P.yig.curve = 2  magnetostatic surface wave (MSSW) curve:
%                    f = gamma*sqrt(H*(H + Meff)),  H = Bscale*|B| + B0
%                    gamma = 2.8 MHz/G, Meff = 4*pi*Ms of YIG = 1780 G
%                    (Du et al., arXiv 2505.09845). H is the field inside the
%                    YIG; Bscale and B0 map the vendor's field B onto it and
%                    are fitted in yig_params so the curve follows the vendor
%                    line over the LUT range.
%   The MSSW curve bends (~3.4 MHz/G near 4 GHz, ~2.85 MHz/G at 13 GHz), so
%   a straight line through it is off by tens of MHz somewhere in the range.
if P.yig.curve == 2
    H = max(P.yig.Bscale*abs(B) + P.yig.B0, 0);
    f = P.yig.gamma*sqrt(H.*(H + P.yig.Meff));
else
    f = P.yig.gamma*abs(B) + P.yig.f_anis;
end
end
