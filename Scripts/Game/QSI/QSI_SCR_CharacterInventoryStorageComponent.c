//------------------------------------------------------------------------------------------------
//! GRAD Quick Slot Interrupt by Gruppe Adler: the last quick slot pressed wins, even while another item is being drawn.
//!
//! Weapons and grenades (right hand). Vanilla: while a switch runs, TryEquipRightHandItem returns false and
//! the request is lost, so the player ends up with the weapon of the first key press. Here the running
//! switch is redirected:
//! - first weapon still being put away: wait for its animation event Weapon_Change_Hide, so that this is not a
//!   faster way to switch. Then request the new one with swap = true, the engine plays its full draw animation.
//!   Not later than the event: shortly after it swap = true skips the draw animation.
//! - otherwise (back to the weapon being put away, wrong weapon already being drawn): empty the hands,
//!   then draw normally.
//! - launchers: the engine draws them by way of the rifle, unless the rifle is in the hand. Until the rifle is
//!   there it does not forget the launcher, whatever else is requested, so the redirect waits for the rifle.
//!
//! Gadgets (left hand). The engine takes a new wanted gadget at any time, but vanilla only looks at the
//! gadget that is already in the hand:
//! - weapon pressed while a gadget is still on its way: vanilla leaves the gadget in the hand, here it is
//!   cancelled.
//! - gadget pressed while it is being put away: vanilla toggles it, here it is taken again.
//! - gadget pressed while the first weapon is still being put away: vanilla draws the wrong weapon before the
//!   gadget, here the first weapon stays.
//! - flares and mines do not allow gadgets (CharacterModifierAttributes): the engine drops the request while one
//!   is being drawn. Here the previous weapon comes back and the gadget is taken once the flare is out of the
//!   hand. When it is fully drawn vanilla puts it away for the gadget, that is kept.
//!
//! Do not interrupt with CMD_Weapon_Change_Hide/Show = -2: the engine then stays in IsChangingItem forever.
//!
//! Only quick bar presses redirect. The game also calls UseItem by itself with the same context (after a
//! gadget was used, for the next mine or flare), that keeps the vanilla behaviour. So do vehicles.
enum QSI_EState
{
	NONE,
	HOLD,		//!< waiting until the running switch may be redirected
	DRAW,		//!< hands emptied, waiting until the engine accepts the normal draw
}

//------------------------------------------------------------------------------------------------
//! Equips a weapon after it was moved from a pouch to its weapon slot
modded class SCR_InvEquipCB
{
	bool m_bQSI_Cancelled;

	//------------------------------------------------------------------------------------------------
	protected override void OnComplete()
	{
		if (m_bQSI_Cancelled)
			m_pItem = null;
		else
			super.OnComplete();
	}
}

//------------------------------------------------------------------------------------------------
modded class SCR_QuickslotEntityContainer
{
	//------------------------------------------------------------------------------------------------
	override void ActivateContainer(SCR_InventorySlotUI slotUI, ChimeraCharacter playerCharacter)
	{
		SCR_CharacterInventoryStorageComponent storage;
		if (playerCharacter)
			storage = SCR_CharacterInventoryStorageComponent.Cast(playerCharacter.FindComponent(SCR_CharacterInventoryStorageComponent));

		if (storage)
			storage.QSI_SetKeyPress(true);

		super.ActivateContainer(slotUI, playerCharacter);

		if (storage)
			storage.QSI_SetKeyPress(false);
	}
}

//------------------------------------------------------------------------------------------------
modded class SCR_CharacterInventoryStorageComponent
{
	//! An accepted request shows up in IsChangingItem a few frames later. If it does not, it was dropped
	protected static const int QSI_ACCEPT_MS = 250;
	//! These only give up on what hangs, nothing waits for them. The longest switch takes about 6 s: lying down, from
	//! a pistol to a launcher
	protected static const int QSI_TIMEOUT_MS = 10000;
	protected static const int QSI_EMPTY_HANDS_TIMEOUT_MS = 3000;

	protected static AnimationEventID s_iQSI_HideEvent = -1;
	protected static AnimationEventID s_iQSI_ShowEvent = -1;
	protected static AnimationEventID s_iQSI_EquippedEvent = -1;

	protected bool m_bQSI_IsListening;
	protected bool m_bQSI_KeyPress;
	protected QSI_EState m_eQSI_State;
	protected IEntity m_QSI_Target;			//!< weapon to end up with
	protected IEntity m_QSI_SwitchingFrom;	//!< weapon in hand when the running switch started
	protected IEntity m_QSI_SwitchingTo;	//!< weapon the engine is currently switching to
	protected bool m_bQSI_IsPutAway;		//!< the running switch is done with the weapon that was in the hand
	protected bool m_bQSI_IsRifleOnTheWay;	//!< the rifle is being drawn only to take the launcher next
	protected IEntity m_QSI_CutShort;		//!< taken back before it was put away, must be drawn before another one
	protected float m_fQSI_SwitchStart;
	protected float m_fQSI_Requested;
	protected float m_fQSI_GadgetPressed;
	protected IEntity m_QSI_GadgetOnItsWay;	//!< pressed, did not reach the hand yet
	protected IEntity m_QSI_Gadget;			//!< gadget to take once the weapon that does not allow it is gone
	protected IEntity m_QSI_LastWeapon;		//!< last weapon in hand that allows gadgets

	//------------------------------------------------------------------------------------------------
	void QSI_SetKeyPress(bool isKeyPress)
	{
		m_bQSI_KeyPress = isKeyPress;
		if (isKeyPress)
			QSI_Listen();
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_Listen()
	{
		SCR_CharacterControllerComponent controller = SCR_CharacterControllerComponent.Cast(QSI_GetController());
		if (m_bQSI_IsListening || !controller || !controller.GetWeaponManagerComponent())
			return;

		if (s_iQSI_HideEvent == -1)
		{
			s_iQSI_HideEvent = GameAnimationUtils.RegisterAnimationEvent("Weapon_Change_Hide");
			s_iQSI_ShowEvent = GameAnimationUtils.RegisterAnimationEvent("Weapon_Change_Show");
			s_iQSI_EquippedEvent = GameAnimationUtils.RegisterAnimationEvent("EquipComplete");
		}

		m_bQSI_IsListening = true;
		controller.GetOnAnimationEvent().Insert(QSI_OnAnimationEvent);
		controller.m_OnGadgetStateChangedInvoker.Insert(QSI_OnGadgetStateChanged);
		controller.m_OnLifeStateChanged.Insert(QSI_OnLifeStateChanged);
		SCR_CompartmentAccessComponent compartmentAccess = SCR_CompartmentAccessComponent.Cast(controller.GetCharacter().GetCompartmentAccessComponent());
		if (compartmentAccess)
			compartmentAccess.GetOnCompartmentEntered().Insert(QSI_OnCompartmentEntered);

		controller.GetWeaponManagerComponent().m_OnWeaponChangeCompleteInvoker.Insert(QSI_OnWeaponChangeComplete);
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_OnAnimationEvent(AnimationEventID animEventType, AnimationEventID animUserString, int intParam, float timeFromStart, float timeToEnd)
	{
		if (animEventType == s_iQSI_HideEvent)
		{
			m_bQSI_IsPutAway = true;
			if (m_eQSI_State == QSI_EState.HOLD)
				QSI_SwapToTarget();
		}
		else if (animEventType == s_iQSI_ShowEvent)
		{
			CharacterControllerComponent controller = QSI_GetController();
			m_bQSI_IsRifleOnTheWay = controller && QSI_IsLauncher(m_QSI_SwitchingTo) && QSI_GetCurrentWeaponEntity(controller) != m_QSI_SwitchingTo;
		}
		else if (animEventType == s_iQSI_EquippedEvent && m_bQSI_IsRifleOnTheWay)
		{
			// Now the rifle is put away for the launcher
			m_bQSI_IsRifleOnTheWay = false;
			m_bQSI_IsPutAway = false;
		}
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_OnWeaponChangeComplete(BaseWeaponComponent weapon)
	{
		// Also called in the middle of a redirected switch
		CharacterControllerComponent controller = QSI_GetController();
		if (controller && !controller.IsChangingItem() && m_eQSI_State != QSI_EState.DRAW)
			QSI_ForgetSwitch();
	}

	//------------------------------------------------------------------------------------------------
	//! Passing out ends the switch, QSI_OnWeaponChangeComplete is not called then
	protected void QSI_OnLifeStateChanged(ECharacterLifeState previousLifeState, ECharacterLifeState newLifeState, bool isJIP)
	{
		QSI_ForgetAll();
	}

	//------------------------------------------------------------------------------------------------
	//! So does getting into a vehicle
	protected void QSI_OnCompartmentEntered(IEntity targetEntity, BaseCompartmentManagerComponent manager, int mgrID, int slotID, bool move)
	{
		QSI_ForgetAll();
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_OnGadgetStateChanged(IEntity gadget, bool isInHand, bool isOnGround)
	{
		if (gadget == m_QSI_GadgetOnItsWay)
			m_QSI_GadgetOnItsWay = null;
	}

	//------------------------------------------------------------------------------------------------
	override bool UseItem(notnull IEntity item, ESlotFunction slotFunction = ESlotFunction.TYPE_GENERIC, SCR_EUseContext context = SCR_EUseContext.FROM_QUICKSLOT)
	{
		bool isKeyPress = m_bQSI_KeyPress;
		m_bQSI_KeyPress = false;

		CharacterControllerComponent controller = QSI_GetController();
		if (!isKeyPress || !controller || GetCurrentCompartment() || controller.IsUsingItem())
			return QSI_UseItemVanilla(item, slotFunction, context);

		if (item.FindComponent(SCR_GadgetComponent))
			return QSI_PressGadget(controller, item, slotFunction, context);

		if (item.FindComponent(BaseWeaponComponent))
			return QSI_PressWeapon(controller, item, slotFunction, context);

		return QSI_UseItemVanilla(item, slotFunction, context);
	}

	//------------------------------------------------------------------------------------------------
	//! Vanilla UseItem, remembers the weapon switch it starts
	protected bool QSI_UseItemVanilla(notnull IEntity item, ESlotFunction slotFunction, SCR_EUseContext context)
	{
		CharacterControllerComponent controller = QSI_GetController();
		IEntity previous;
		bool wasChanging;
		if (controller)
		{
			previous = QSI_GetCurrentWeaponEntity(controller);
			wasChanging = controller.IsChangingItem();
		}

		// Drawn from empty hands, there is no weapon to go back to
		if (!previous && !wasChanging && item.FindComponent(BaseWeaponComponent))
			m_QSI_LastWeapon = null;

		IEntity target = QSI_GetVanillaTarget(item, previous);
		bool isInWeaponSlot = QSI_IsInWeaponSlot(target);
		m_Callback.m_bQSI_Cancelled = false;
		bool result = super.UseItem(item, slotFunction, context);

		// Pressing the slot of the weapon in hand toggles its muzzle, that is not a switch.
		// Vanilla can return false although a weapon is on its way from the pouch or was already moved from it
		bool isStarted = result || (!isInWeaponSlot && (!m_Callback.m_pItem || m_Callback.m_pItem == target));
		if (isStarted && !wasChanging && previous != target && item.FindComponent(BaseWeaponComponent) && !item.FindComponent(SCR_GadgetComponent))
			QSI_SwitchStarted(previous, target);

		return result;
	}

	//------------------------------------------------------------------------------------------------
	//! Vanilla takes the next kind of grenade if the pressed one is of the type already in hand
	protected IEntity QSI_GetVanillaTarget(notnull IEntity item, IEntity current)
	{
		if (!current)
			return item;

		BaseWeaponComponent weapon = BaseWeaponComponent.Cast(item.FindComponent(BaseWeaponComponent));
		BaseWeaponComponent currentWeapon = BaseWeaponComponent.Cast(current.FindComponent(BaseWeaponComponent));
		if (!weapon || !currentWeapon || weapon.GetWeaponType() != currentWeapon.GetWeaponType() || !WEAPON_TYPES_THROWABLE.Contains(weapon.GetWeaponType()))
			return item;

		SCR_InventoryStorageManagerComponent inventory = SCR_InventoryStorageManagerComponent.Cast(QSI_GetController().GetInventoryStorageManager());
		if (!inventory)
			return item;

		IEntity next = inventory.FindNextWeaponOfType(weapon.GetWeaponType(), current);
		if (next)
			return next;

		return item;
	}

	//------------------------------------------------------------------------------------------------
	protected bool QSI_PressWeapon(notnull CharacterControllerComponent controller, notnull IEntity item, ESlotFunction slotFunction, SCR_EUseContext context)
	{
		// E.g. mines while prone
		BaseWeaponComponent weapon = BaseWeaponComponent.Cast(item.FindComponent(BaseWeaponComponent));
		if (weapon.CanBeEquipped(controller) != ECanBeEquippedResult.OK)
			return false;

		QSI_StopGadget();
		bool isGadgetCancelled = QSI_CancelGadgetOnItsWay(controller);
		if (QSI_IsRedirectable(controller))
		{
			SCR_GadgetManagerComponent gadgetManager = SCR_GadgetManagerComponent.GetGadgetManager(controller.GetCharacter());
			if (gadgetManager)
				gadgetManager.RemoveHeldGadget();

			return QSI_Redirect(controller, item);
		}

		// Only the gadget had to go. Vanilla would toggle the muzzle of the weapon now
		if (isGadgetCancelled && item == QSI_GetCurrentWeaponEntity(controller))
			return true;

		return QSI_UseItemVanilla(item, slotFunction, context);
	}

	//------------------------------------------------------------------------------------------------
	protected bool QSI_PressGadget(notnull CharacterControllerComponent controller, notnull IEntity item, ESlotFunction slotFunction, SCR_EUseContext context)
	{
		m_fQSI_GadgetPressed = QSI_Now();
		m_QSI_GadgetOnItsWay = item;
		QSI_StopGadget();

		SCR_GadgetComponent gadget = SCR_GadgetComponent.Cast(item.FindComponent(SCR_GadgetComponent));
		bool isRedirectable = gadget.CanBeHeld() && QSI_IsRedirectable(controller);
		IEntity current = QSI_GetCurrentWeaponEntity(controller);
		if (isRedirectable && !(QSI_AllowsGadgets(current) && QSI_AllowsGadgets(QSI_GetComingWeapon())))
		{
			QSI_TakeGadgetLater(controller, item);
			return true;
		}

		bool result;
		SCR_GadgetManagerComponent gadgetManager = SCR_GadgetManagerComponent.GetGadgetManager(controller.GetCharacter());
		if (gadgetManager && item == controller.GetAttachedGadgetAtLeftHandSlot() && item != controller.GetInputContext().GetWantedLefHandGadgetEntity())
		{
			// Still in the hand, but on its way out
			gadgetManager.SetGadgetMode(item, EGadgetMode.IN_HAND);
			result = true;
		}
		else
		{
			result = QSI_UseItemVanilla(item, slotFunction, context);
		}

		// The weapon pressed before was the wrong key: keep the one that is still being put away
		if (result && isRedirectable)
		{
			if (m_QSI_CutShort)
				QSI_Redirect(controller, m_QSI_CutShort);
			else if (m_eQSI_State != QSI_EState.DRAW && current && current == m_QSI_SwitchingFrom)
				QSI_Redirect(controller, current);
		}

		return result;
	}

	//------------------------------------------------------------------------------------------------
	//! A weapon that does not allow gadgets is in the way. The gadget must not be requested before it is out of
	//! the hand: the engine would drop the request, or empty the right hand after the switch
	protected void QSI_TakeGadgetLater(notnull CharacterControllerComponent controller, notnull IEntity item)
	{
		if (controller.GetInputContext().GetWantedLefHandGadgetEntity() != item)
			controller.RemoveGadgetFromHand(false);

		m_QSI_Gadget = item;
		GetGame().GetCallqueue().CallLater(QSI_UpdateGadget, 0, true);

		if (QSI_AllowsGadgets(QSI_GetComingWeapon()))
			return;

		if (m_QSI_LastWeapon)
			QSI_Redirect(controller, m_QSI_LastWeapon);
		else
			QSI_Stop();
	}

	//------------------------------------------------------------------------------------------------
	//! Take the gadget as soon as no weapon is in the way that does not allow it
	protected void QSI_UpdateGadget()
	{
		CharacterControllerComponent controller = QSI_GetController();
		if (!controller || !m_QSI_Gadget || controller.GetLifeState() != ECharacterLifeState.ALIVE || GetCurrentCompartment() || !controller.GetInventoryStorageManager().Contains(m_QSI_Gadget) || QSI_Now() - m_fQSI_GadgetPressed > QSI_TIMEOUT_MS)
		{
			QSI_StopGadget();
			return;
		}

		IEntity wanted = controller.GetInputContext().GetWantedLefHandGadgetEntity();
		if (wanted == m_QSI_Gadget && controller.GetAttachedGadgetAtLeftHandSlot() == m_QSI_Gadget)
		{
			QSI_StopGadget();
			return;
		}

		if (m_eQSI_State == QSI_EState.HOLD)
			return;

		if (QSI_IsChanging(controller))
		{
			// No weapon to go back to: empty hands
			if (!QSI_AllowsGadgets(QSI_GetComingWeapon()))
			{
				if (controller.TryEquipRightHandItem(null, EEquipItemType.EEquipTypeUnarmedContextual, true))
					QSI_ForgetSwitch();

				return;
			}

			// The engine goes by the weapon that is being put away until the switch ends
			if (!QSI_AllowsGadgets(QSI_GetCurrentWeaponEntity(controller)) || !QSI_AllowsGadgets(m_QSI_SwitchingFrom))
				return;
		}

		SCR_GadgetManagerComponent gadgetManager = SCR_GadgetManagerComponent.GetGadgetManager(controller.GetCharacter());
		if (gadgetManager && wanted != m_QSI_Gadget)
			gadgetManager.SetGadgetMode(m_QSI_Gadget, EGadgetMode.IN_HAND);
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_StopGadget()
	{
		if (m_QSI_Gadget)
			GetGame().GetCallqueue().Remove(QSI_UpdateGadget);

		m_QSI_Gadget = null;
	}

	//------------------------------------------------------------------------------------------------
	//! \return weapon that will be in the hand after the running switch
	protected IEntity QSI_GetComingWeapon()
	{
		if (m_eQSI_State != QSI_EState.NONE)
			return m_QSI_Target;

		return m_QSI_SwitchingTo;
	}

	//------------------------------------------------------------------------------------------------
	//! \return false for flares and mines
	protected bool QSI_AllowsGadgets(IEntity weapon)
	{
		if (!weapon)
			return true;

		InventoryItemComponent item = InventoryItemComponent.Cast(weapon.FindComponent(InventoryItemComponent));
		if (!item)
			return true;

		CharacterModifierAttributes attributes = CharacterModifierAttributes.Cast(item.FindAttribute(CharacterModifierAttributes));
		return !attributes || attributes.IsGadgetUseAllowed();
	}

	//------------------------------------------------------------------------------------------------
	//! \return true if a gadget was requested but did not reach the hand yet
	protected bool QSI_CancelGadgetOnItsWay(notnull CharacterControllerComponent controller)
	{
		IEntity wanted = controller.GetInputContext().GetWantedLefHandGadgetEntity();
		if (!wanted || wanted == controller.GetAttachedGadgetAtLeftHandSlot())
			return false;

		// Otherwise it is hidden for a while, vanilla handles that
		if (!QSI_IsChanging(controller) && wanted != m_QSI_GadgetOnItsWay)
			return false;

		controller.RemoveGadgetFromHand(false);
		return true;
	}

	//------------------------------------------------------------------------------------------------
	//! End up with this weapon instead of the one the engine is switching to
	protected bool QSI_Redirect(notnull CharacterControllerComponent controller, notnull IEntity item)
	{
		// Hands are empty already, just draw the other weapon
		if (m_eQSI_State == QSI_EState.DRAW)
		{
			m_QSI_Target = item;
			return true;
		}

		// Back to the weapon that is coming anyway
		if (item == m_QSI_SwitchingTo)
		{
			QSI_Stop();
			return true;
		}

		// The other weapon is still being moved from its pouch
		if (m_Callback.m_pItem)
		{
			m_Callback.m_bQSI_Cancelled = true;
			if (item == QSI_GetCurrentWeaponEntity(controller) && !controller.IsChangingItem())
			{
				QSI_Stop();
				QSI_ForgetSwitch();
				return true;
			}
		}

		m_QSI_Target = item;
		m_fQSI_Requested = QSI_Now();
		if (m_eQSI_State == QSI_EState.NONE)
			GetGame().GetCallqueue().CallLater(QSI_Update, 0, true);

		m_eQSI_State = QSI_EState.HOLD;
		QSI_Update();
		return true;
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_Update()
	{
		CharacterControllerComponent controller = QSI_GetController();
		if (!controller || !m_QSI_Target || controller.GetLifeState() != ECharacterLifeState.ALIVE || GetCurrentCompartment())
		{
			QSI_ForgetAll();
			return;
		}

		if (m_eQSI_State == QSI_EState.DRAW)
			QSI_UpdateDraw(controller);
		else
			QSI_UpdateHold(controller);
	}

	//------------------------------------------------------------------------------------------------
	//! The hands were emptied
	protected void QSI_UpdateDraw(notnull CharacterControllerComponent controller)
	{
		// The first weapon was not put away yet when it was taken back, a third one has to wait for it
		IEntity weapon = m_QSI_CutShort;
		if (!weapon)
			weapon = m_QSI_Target;

		// A weapon that lost its slot to the wrong one is in no storage while that one is drawn
		bool isInInventory = controller.GetInventoryStorageManager().Contains(weapon);
		if (QSI_Now() - m_fQSI_Requested > QSI_EMPTY_HANDS_TIMEOUT_MS)
		{
			QSI_Stop();
			if (isInInventory && !QSI_GetCurrentWeaponEntity(controller))
				controller.TryRecoverLastRightHandItem();

			return;
		}

		if (isInInventory && controller.CanEngageChangeItem())
			QSI_Draw(controller, weapon, null);
	}

	//------------------------------------------------------------------------------------------------
	//! A switch to another weapon than the target is running
	protected void QSI_UpdateHold(notnull CharacterControllerComponent controller)
	{
		if (QSI_Now() - m_fQSI_Requested > QSI_TIMEOUT_MS)
		{
			QSI_Stop();
			return;
		}

		// Let the wrong one be drawn then. Vanilla can always swap the two while it is in the hand, but from empty
		// hands only if there is enough space
		if (!controller.GetInventoryStorageManager().Contains(m_QSI_Target))
			return;

		// The running switch ended before it could be redirected
		IEntity current = QSI_GetCurrentWeaponEntity(controller);
		if (!QSI_IsChanging(controller))
		{
			m_QSI_CutShort = null;
			if (current == m_QSI_Target)
				QSI_Stop();
			else
				QSI_Draw(controller, m_QSI_Target, current);

			return;
		}

		if (m_QSI_CutShort || QSI_IsLauncherQueued(current))
			return;

		// A flare replaced by another one disappears without an animation
		if (current == m_QSI_SwitchingTo)
			m_bQSI_IsPutAway = true;

		if (current != m_QSI_Target)
		{
			// The rifle is on its way to the launcher anyway
			if (QSI_IsLauncher(m_QSI_Target) && QSI_IsPrimary(m_QSI_SwitchingTo) && !QSI_IsLauncher(m_QSI_SwitchingTo))
				return;

			if (current && !m_bQSI_IsPutAway)
				return;
		}

		if (!controller.TryEquipRightHandItem(null, EEquipItemType.EEquipTypeUnarmedContextual, true))
			return;

		if (current == m_QSI_Target && !m_bQSI_IsPutAway)
			m_QSI_CutShort = current;

		m_eQSI_State = QSI_EState.DRAW;
		m_fQSI_Requested = QSI_Now();
	}

	//------------------------------------------------------------------------------------------------
	//! The weapon in the hand was just put away: go on with the target. QSI_Update takes care of what is not possible here
	protected void QSI_SwapToTarget()
	{
		CharacterControllerComponent controller = QSI_GetController();
		if (!controller || !m_QSI_Target || m_QSI_CutShort)
			return;

		IEntity current = QSI_GetCurrentWeaponEntity(controller);
		if (!current || current == m_QSI_Target || QSI_IsLauncherQueued(current) || !QSI_IsInWeaponSlot(m_QSI_Target))
			return;

		// It would be drawn directly, without the rifle
		if (QSI_IsLauncher(m_QSI_Target) && !QSI_IsPrimary(current))
			return;

		if (controller.TryEquipRightHandItem(m_QSI_Target, EEquipItemType.EEquipTypeWeapon, true))
			QSI_DrawStarted(m_QSI_Target, null);
	}

	//------------------------------------------------------------------------------------------------
	//! Start a normal switch
	//! \param[in] from weapon that is put away first, null if the hands are empty
	protected void QSI_Draw(notnull CharacterControllerComponent controller, notnull IEntity weapon, IEntity from)
	{
		if (QSI_IsInWeaponSlot(weapon))
		{
			if (controller.TryEquipRightHandItem(weapon, EEquipItemType.EEquipTypeWeapon, false))
				QSI_DrawStarted(weapon, from);

			return;
		}

		// In a pouch: moved to its weapon slot first, the callback draws it then. Like vanilla UseItem, which could
		// take the next kind of grenade instead
		SCR_InventoryStorageManagerComponent inventory = SCR_InventoryStorageManagerComponent.Cast(controller.GetInventoryStorageManager());
		m_Callback.m_pItem = weapon;
		m_Callback.m_Controller = controller;
		m_Callback.m_bQSI_Cancelled = false;
		if (inventory)
			inventory.EquipWeapon(weapon, m_Callback, false);

		QSI_DrawStarted(weapon, from);
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_DrawStarted(notnull IEntity weapon, IEntity from)
	{
		IEntity cutShort = m_QSI_CutShort;
		QSI_SwitchStarted(from, weapon);
		m_QSI_CutShort = cutShort;
		if (weapon == m_QSI_Target)
		{
			QSI_Stop();
			return;
		}

		m_eQSI_State = QSI_EState.HOLD;
		m_fQSI_Requested = QSI_Now();
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_SwitchStarted(IEntity from, IEntity to)
	{
		m_QSI_SwitchingFrom = from;
		m_QSI_SwitchingTo = to;
		m_QSI_CutShort = null;
		m_bQSI_IsPutAway = !from;
		m_bQSI_IsRifleOnTheWay = false;
		m_fQSI_SwitchStart = QSI_Now();
		if (from && QSI_AllowsGadgets(from))
			m_QSI_LastWeapon = from;
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_ForgetSwitch()
	{
		m_QSI_SwitchingFrom = null;
		m_QSI_SwitchingTo = null;
		m_QSI_CutShort = null;
		m_bQSI_IsPutAway = false;
		m_bQSI_IsRifleOnTheWay = false;
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_ForgetAll()
	{
		QSI_Stop();
		QSI_StopGadget();
		QSI_ForgetSwitch();
		m_QSI_GadgetOnItsWay = null;
	}

	//------------------------------------------------------------------------------------------------
	protected void QSI_Stop()
	{
		if (m_eQSI_State != QSI_EState.NONE)
			GetGame().GetCallqueue().Remove(QSI_Update);

		m_eQSI_State = QSI_EState.NONE;
		m_QSI_Target = null;
	}

	//------------------------------------------------------------------------------------------------
	//! \return true if a weapon switch is running
	protected bool QSI_IsRedirectable(notnull CharacterControllerComponent controller)
	{
		if (m_eQSI_State == QSI_EState.DRAW)
			return true;

		bool isChanging = QSI_IsChanging(controller);
		if (!isChanging)
			QSI_ForgetSwitch();

		return isChanging;
	}

	//------------------------------------------------------------------------------------------------
	protected bool QSI_IsChanging(notnull CharacterControllerComponent controller)
	{
		return controller.IsChangingItem() || (m_QSI_SwitchingTo && QSI_Now() - m_fQSI_SwitchStart < QSI_ACCEPT_MS);
	}

	//------------------------------------------------------------------------------------------------
	//! \return true if a launcher is requested and the rifle it is drawn by way of is not in the hand yet
	protected bool QSI_IsLauncherQueued(IEntity current)
	{
		return QSI_IsLauncher(m_QSI_SwitchingTo) && !QSI_IsPrimary(current);
	}

	//------------------------------------------------------------------------------------------------
	protected bool QSI_IsLauncher(IEntity item)
	{
		if (!item)
			return false;

		BaseWeaponComponent weapon = BaseWeaponComponent.Cast(item.FindComponent(BaseWeaponComponent));
		return weapon && weapon.GetWeaponType() == EWeaponType.WT_ROCKETLAUNCHER;
	}

	//------------------------------------------------------------------------------------------------
	//! \return true for rifles and launchers
	protected bool QSI_IsPrimary(IEntity item)
	{
		if (!item)
			return false;

		BaseWeaponComponent weapon = BaseWeaponComponent.Cast(item.FindComponent(BaseWeaponComponent));
		return weapon && weapon.GetWeaponType() != EWeaponType.WT_HANDGUN && !WEAPON_TYPES_THROWABLE.Contains(weapon.GetWeaponType());
	}

	//------------------------------------------------------------------------------------------------
	protected bool QSI_IsInWeaponSlot(notnull IEntity item)
	{
		return GetWeaponStorage() && GetWeaponStorage().Contains(item);
	}

	//------------------------------------------------------------------------------------------------
	protected IEntity QSI_GetCurrentWeaponEntity(notnull CharacterControllerComponent controller)
	{
		BaseWeaponManagerComponent weaponManager = controller.GetWeaponManagerComponent();
		if (!weaponManager || !weaponManager.GetCurrentSlot())
			return null;

		return weaponManager.GetCurrentSlot().GetWeaponEntity();
	}

	//------------------------------------------------------------------------------------------------
	protected CharacterControllerComponent QSI_GetController()
	{
		ChimeraCharacter character = ChimeraCharacter.Cast(GetOwner());
		if (!character)
			return null;

		return character.GetCharacterController();
	}

	//------------------------------------------------------------------------------------------------
	protected float QSI_Now()
	{
		return GetGame().GetWorld().GetWorldTime();
	}
}
